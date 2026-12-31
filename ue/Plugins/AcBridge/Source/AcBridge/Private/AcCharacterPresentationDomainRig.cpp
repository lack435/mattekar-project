// Runtime-rig composition slice of UAcCharacterPresentationDomain, split verbatim out of
// AcCharacterPresentationDomain.cpp (which was at the 1500-line hygiene ceiling). This holds the
// zero-cook world-art runtime-rig application path (ApplyCommittedCharacterRig[Steady],
// ApplyAuthoritativeRuntimeRig, MaintainRuntimeRigComposition, ClearRuntimeAuthoritativePlayback)
// and the file-local anim helpers it exclusively uses. TickDomain and the lifecycle/epoch methods
// stay in AcCharacterPresentationDomain.cpp; every method here is a UAcCharacterPresentationDomain
// member declared in the shared header, so this is pure code motion.

#include "AcCharacterPresentationDomain.h"
#include "AcRetainedPartPresentation.h"
#include "AcRetainedPartAnimInstance.h"
#include "AcCrowdTuning.h"
#include "AcHoldPacing.h"
#include "AcLowerBodySplit.h"
#include "AcNativeServerPath.h"
#include "AcCharacterPresentationParticipants.h"
#include "AcCharacterTextureRemaps.h"
#include "AcCharacterPresentationUtilities.h"
#include "ac_animation_policy.h"

#include "AcAuthoredPropComponent.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "AcPartFollowerComponent.h"
#include "AcLegacyViewDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "AcTeleportGate.h"
#include "Util/AcManifest.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarPlayerSettings.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Containers/Ticker.h"
#include "Misc/Crc.h"
#include "HAL/PlatformTime.h"
#include "Engine/GameInstance.h"
#include "Engine/StreamableManager.h"
#include "UObject/StrongObjectPtr.h"
#include "AcDomainProfile.h"
#include "AcCharacterLod.h"
#include "AcBridgeReader.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

// A2e: the framerate the datpipe authoritative full-clip descriptors bake at
// (RuntimeContentArchive.DefaultAnimationFps). The server publishes playback_frame as an absolute raw
// frame index, so the position in the baked sequence is frame / this fps. MUST match the datpipe
// constant (hand-mirrored, like RuntimeSkeletalMotionKey).
static constexpr float AcRuntimeAuthoritativeAnimFps = 30.0f;

// A change of clothes keeps the previous outfit at most this long while the new one is built (#9280); a part that is
// still loading after that shows the Classic body in the new clothes.
static constexpr double AcOutfitHoldSeconds = 2.0;

// A character new in view stays unseen at most this long while a worker puts its first outfit together (#9372), a few
// frames as a rule; it would otherwise flash its Classic body first. After that it shows the Classic body.
static constexpr double AcOutfitAwaitSeconds = 0.25;

static TAutoConsoleVariable<int32> CVarCharacterPoseRate(
	TEXT("ac.CharacterPoseRate"), 1,
	TEXT("1 (default) re-poses a player or NPC less often where it costs nothing to see (#4702), as ac.CreaturePilot.PoseRate ")
	TEXT("does for remastered creatures: every 4th frame at character level 3 or once it has not been drawn lately (a ")
	TEXT("remastered creature's hidden retail rig goes by its distance); the local player and the selected target every frame. 0 poses every character every frame (A/B)."),
	ECVF_Default);

void UAcCharacterPresentationDomain::RefreshPoseView(const FAcFrameContextV2& Ctx)
{
	PosePlayerGuid = Ctx.PlayerGuid;
	if (Ctx.Reader)
	{
		FAcSelectionState Selection;
		if (Ctx.Reader->ReadSelection(SelectionLastSeq, Selection))
		{
			SelectedObjectId = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0u;
		}
	}
	// The screen-size measure the character LOD budget uses (UAcCharacterLodDomain::TickDomain).
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	bPoseViewValid = Camera != nullptr;
	if (Camera)
	{
		const FMinimalViewInfo& View = Camera->GetCameraCacheView();
		const double HalfFov = FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(View.FOV), 1.0, 170.0)) * 0.5;
		PoseScreenMultiple = 0.5 * FMath::Max(1.0, static_cast<double>(View.AspectRatio)) / FMath::Tan(HalfFov);
		PoseViewLocation = View.Location;
	}
}

bool UAcCharacterPresentationDomain::IsAlwaysFullyPosed(uint32 ObjectId) const
{
	return ObjectId != 0 && (ObjectId == PosePlayerGuid || ObjectId == SelectedObjectId);
}

bool UAcCharacterPresentationDomain::IsPoseDue(uint32 ObjectId, const ASkeletalMeshActor& Actor) const
{
	const USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent();
	if (CVarCharacterPoseRate.GetValueOnGameThread() == 0 || !bPoseViewValid || !Component || IsAlwaysFullyPosed(ObjectId))
	{
		return true;
	}
	// A remastered creature draws its pilot, which copies this rig's bones and keeps it out of the main pass: never drawn
	// itself, it posed every 4th frame and the pilot copied a stepped walk (#7283). It goes by its distance instead; the
	// pilot throttles its own copies once it is not drawn.
	const bool bPiloted = !Component->bRenderInMainPass;
	const bool bDrawnLately = Component->IsVisible() && (bPiloted || Component->WasRecentlyRendered(0.2f));
	// The crowd budget's level where it places this character (a forced LOD), else its screen size's.
	int32 Level = Component->GetForcedLOD() - 1;
	if (Level < 0 && bDrawnLately)
	{
		const double Distance = FVector::Dist(Component->Bounds.Origin, PoseViewLocation);
		Level = AcCharacterLod::ComfortLevel(2.0 * PoseScreenMultiple * Component->Bounds.SphereRadius / FMath::Max(1.0, Distance));
	}
	return AcCharacterLod::IsPoseDue(GFrameCounter, ObjectId, AcCharacterLod::PoseInterval(Level, bDrawnLately));
}

// The engine drops a bone update while the mesh was not drawn in the last second
// (USkinnedMeshComponent::SendRenderDynamicData_Concurrent; never in the editor, PIE included), and a rig this domain
// poses never refreshes itself (bNoSkeletonUpdate). So a motion that finished undrawn stayed drawn part way (#9337).
static void AcNotePoseSend(const USkeletalMeshComponent& Component, FAcActorMirrorState& State)
{
	State.bPoseSendDropped = !GIsEditor && !Component.bRecentlyRendered &&
		Component.VisibilityBasedAnimTickOption != EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
}

/** Once the pose rests, sends it if it was dropped: one send per motion, none while an undrawn rig still moves. */
static void AcSendRestingPose(USkeletalMeshComponent& Component, FAcActorMirrorState& State)
{
	if (State.bPoseSendDropped)
	{
		State.bPoseSendDropped = false;
		// The engine's public way to force the next bone update; the unseen jump to this pose must not blur either.
		Component.ClearMotionVector();
	}
}

// A missing single-node instance cannot accept a playback rate.
/** #7283 (b): how long a creature on the server's path fades from its old clip into a new one. */

static void AcSetSingleNodeRate(USkeletalMeshComponent* C, float Rate)
{
	if (C != nullptr && C->GetSingleNodeInstance() != nullptr) { C->SetPlayRate(Rate); }
}

void UAcCharacterPresentationDomain::PoseDyingCreature(const FAcFrameContextV2& Ctx,
	const FAcAnimatedObjectPresentationFrameV1& Published, ASkeletalMeshActor& Actor)
{
	const AcObject& Object = Published.Object;
	FAcActorMirrorState& State = UpdateRuntimeAnimationCursor(Ctx, Published, true);
	USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent();
	if (Component && State.bUsingAuthoritativePlayback && State.AuthoritativePlaybackDid == Object.playback_anim_id &&
		Component->GetSingleNodeInstance() && Component->GetSingleNodeInstance()->GetAnimationAsset())
	{
		// The live actor already bound the compatible sequence and its resolved appearance.
		// Keep that mesh and its material overrides through the final pose.
		const float Length = Component->GetSingleNodeInstance()->GetAnimationAsset()->GetPlayLength();
		const float Position = FMath::Clamp(Object.playback_frame / AcRuntimeAuthoritativeAnimFps,
			0.0f, FMath::Max(0.0f, Length - KINDA_SMALL_NUMBER));
		Component->SetPosition(Position, false);
		Component->SetPlayRate(0.0f);
		Component->TickAnimation(0.0f, false);
		Component->RefreshBoneTransforms();
		Component->bNoSkeletonUpdate = true;
		State.AuthoritativePositionedFrame = Object.playback_frame;
		return;
	}
	// Both packets may have arrived in one source observation. Bind the known death clip now.
	ApplyCommittedCharacterRigSteady(Object, Actor, State, {});
}

void UAcCharacterPresentationDomain::ApplyCommittedCharacterRigSteady(
	const AcObject& Object, ASkeletalMeshActor& Actor, FAcActorMirrorState& State,
	TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges)
{
	// The Restored outfit gate reads this object's live customization (issue #2722).
	TGuardValue<uint32> PresentingObject(PresentingObjectId, Object.object_id);
	TGuardValue<TConstArrayView<AcCore::FTextureMapChange>> PresentingTextures(
		PresentingPartTextureChanges, PartTextureChanges);
	TGuardValue<uint32> PresentingCell(PresentingCellId, Object.cell_id);
	TGuardValue<uint32> PresentingFlags(PresentingObjectFlags, Object.flags);
	TGuardValue<uint32> PresentingClass(PresentingWeenieClassId, Object.weenie_class_id);
	TGuardValue<bool> PoseDue(bPresentingPoseDue, IsPoseDue(Object.object_id, Actor));
	USkeletalMesh* Drawn = Actor.GetSkeletalMeshComponent() ? Actor.GetSkeletalMeshComponent()->GetSkeletalMeshAsset() : nullptr;
	const double Now = FPlatformTime::Seconds();
	const bool bMayHold = Drawn && FindRestoredOutfit(*Drawn) &&
		(State.OutfitHeldSinceSeconds == 0.0 || Now - State.OutfitHeldSinceSeconds < AcOutfitHoldSeconds);
	TGuardValue<USkeletalMesh*> HeldOutfit(PresentingHeldOutfit, bMayHold ? Drawn : nullptr);
	TGuardValue<FAcPresentedOutfit*> OutfitMemo(PresentingOutfitMemo, &State.PresentedOutfit);
	TGuardValue<bool> PresentedHeld(bPresentedHeldOutfit, false);
	TGuardValue<bool> OutfitBuilding(bPresentingOutfitBuilding, false);
	const double WaitingSince = State.BodyPresentedFrame == 0 ? State.OutfitAwaitedSinceSeconds : State.OutfitHeldSinceSeconds;
	TGuardValue<bool> MayAwaitPalettes(bPresentingMayAwaitPalettes, (State.BodyPresentedFrame == 0 || bMayHold) &&
		(WaitingSince == 0.0 || Now - WaitingSince < AcOutfitAwaitSeconds));
	TGuardValue<bool> Unseen(bPresentingUnseen, State.BodyPresentedFrame == 0);
	TGuardValue<bool> AwaitedPieces(bPresentingAwaitedPieces, State.bOutfitAwaitedPieces);
	TGuardValue<bool> ReadsInputs(bPresentingReadsInputs, false);
	if (!Drawn && State.BodyPresentedFrame == 0)
	{
		PrefetchPresentingOutfit(Object.setup_id);
	}
	ON_SCOPE_EXIT
	{
		State.bOutfitAwaitedPieces = bPresentingUnseen && bPresentingAwaitedPieces;
		// The build may have finished between two asks this frame, so go by what the actor draws in the end.
		const USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent();
		const bool bHeld = bPresentedHeldOutfit && Component && Component->GetSkeletalMeshAsset() == PresentingHeldOutfit;
		State.OutfitHeldSinceSeconds = !bHeld ? 0.0
			: State.OutfitHeldSinceSeconds != 0.0 ? State.OutfitHeldSinceSeconds : Now;
		const USkeletalMesh* Presented = Component ? Component->GetSkeletalMeshAsset() : nullptr;
		// The build has its whole wait after the reads, as it had when they held the frame. They may have held this one: ask the clock again.
		if (bPresentingReadsInputs && State.OutfitAwaitedSinceSeconds != 0.0)
		{
			State.OutfitReadSeconds = FPlatformTime::Seconds() - State.OutfitAwaitedSinceSeconds;
		}
		const bool bAwaits = State.BodyPresentedFrame == 0 && bPresentingOutfitBuilding && Presented && !FindRestoredOutfit(*Presented) &&
			(State.OutfitAwaitedSinceSeconds == 0.0 ||
				Now - State.OutfitAwaitedSinceSeconds < AcOutfitAwaitSeconds + State.OutfitReadSeconds);
		if (!bAwaits && State.OutfitAwaitedSinceSeconds != 0.0)
		{
			UE_LOG(LogAcCharacter, Verbose, TEXT("new character setup 0x%08X shown %.0f ms after it appeared, %s its outfit"),
				Object.setup_id, (Now - State.OutfitAwaitedSinceSeconds) * 1000.0,
				Presented && FindRestoredOutfit(*Presented) ? TEXT("in") : TEXT("still without"));
		}
		State.OutfitAwaitedSinceSeconds = !bAwaits ? 0.0
			: State.OutfitAwaitedSinceSeconds != 0.0 ? State.OutfitAwaitedSinceSeconds : Now;
		State.OutfitReadSeconds = bAwaits ? State.OutfitReadSeconds : 0.0;
		if (State.BodyPresentedFrame == 0 && Presented && !bAwaits)
		{
			State.BodyPresentedFrame = GFrameCounter;
		}
	};
	// An authoritative rig is posed here: ApplyAuthoritativeRuntimeRig refreshes its bones when the
	// retail cursor moves and HoldRuntimeRig keeps them. Its clock is stopped, so the component's
	// own tick would only re-evaluate the same pose every frame (#3816). Re-derived on every exit,
	// so a rig that leaves authoritative playback resumes on its next component tick (this domain
	// runs after the actor tick groups).
	ON_SCOPE_EXIT
	{
		if (USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent())
		{
			Component->bNoSkeletonUpdate = State.bUsingAuthoritativePlayback;
		}
	};
	if (FAcReviewClip* Review = ReviewClips.Find(Object.object_id))
	{
		if (ApplyReviewClip(Object.setup_id, *Review, Actor, State))
		{
			return;
		}
	}
	else if (ReleasedReviewClips.Remove(Object.object_id))
	{
		ClearRuntimeAuthoritativePlayback(Actor, State);
	}
	const FAcAnimationCursorSampler::FSample& Cursor = State.DisplayAnimationCursor;
	if (!Cursor.IsValid() && State.bUsingAuthoritativePlayback &&
		State.AppliedRuntimeSetupId == Object.setup_id && HoldRuntimeRig(Object.setup_id, Actor, State))
	{
		return;
	}
	ApplyCommittedCharacterRig(Object.setup_id, Object.anim_state, Cursor.Node.AnimationId,
		static_cast<float>(Cursor.Cursor), static_cast<float>(Cursor.Node.SignedFps),
		Cursor.Node.Generation, Cursor.IsValid() ? Cursor.Node.Flags : 0u, Actor, State);
}

void UAcCharacterPresentationDomain::SetReviewClip(uint32 ObjectId, uint32 AnimId, float Frame)
{
	FAcReviewClip& Review = ReviewClips.FindOrAdd(ObjectId);
	if (Review.AnimId != AnimId)
	{
		const bool bEverPosed = Review.bEverPosed;
		Review = FAcReviewClip{};
		Review.AnimId = AnimId;
		Review.bEverPosed = bEverPosed;
	}
	Review.Frame = Frame;
}

bool UAcCharacterPresentationDomain::ApplyReviewClip(
	uint32 SetupId, FAcReviewClip& Review, ASkeletalMeshActor& Actor, FAcActorMirrorState& State)
{
	if (!HasRuntimeRig(SetupId) || !RuntimeSkeletalCache)
	{
		Review.PosedFrame.Reset();
		return false;
	}
	TGuardValue<bool> Presenting(bPresentingReviewClip, true);
	if (!ApplyAuthoritativeRuntimeRig(SetupId, 0, Review.AnimId, Review.Frame, 0.0f, 0,
		AC_PLAYBACK_VALID, Actor, State))
	{
		Review.PosedFrame.Reset();
		// The clip is still loading: keep the current pose rather than flick back to live.
		return HoldRuntimeRig(SetupId, Actor, State);
	}
	Review.PosedFrame = Review.Frame;
	Review.bEverPosed = true;
	if (const UAcRuntimeAnimSequence* Sequence = RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, Review.AnimId))
	{
		Review.FrameCount = Sequence->GetPlayLength() * AcRuntimeAuthoritativeAnimFps;
		Review.ClipParts = Sequence->GetRawPartCount();
	}
	// The Classic rig's parts, not the presented mesh's bones: a Restored outfit appends garment seam ghosts (#4520).
	if (const USkeletalMesh* Mesh = RuntimeSkeletalCache->FindBoundSkeletalMesh(SetupId, Review.AnimId))
	{
		Review.RigParts = Mesh->GetRefSkeleton().GetNum() - 1;
	}
	return true;
}

void UAcCharacterPresentationDomain::ClearRuntimeAuthoritativePlayback(
	ASkeletalMeshActor& Actor, FAcActorMirrorState& State)
{
	if (!State.bUsingAuthoritativePlayback)
	{
		return;
	}
	State.bUsingAuthoritativePlayback = false;
	State.AuthoritativePlaybackDid = 0;
	State.AuthoritativePlaybackSeq = 0;
	State.AuthoritativePositionedFrame.Reset();
	State.AppliedRetainedParts = {};
	State.ResetAppliedMesh();
	// Leaving the source route never starts an independent presentation clock.
	if (USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent())
	{
		if (UAcRetainedPartAnimInstance* Instance = Cast<UAcRetainedPartAnimInstance>(Component->GetAnimInstance()))
		{
			Instance->SetRetainedParts(0, {});
			Instance->SetLowerBody({}, FAcLowerBodySplit(), 0.0f);
		}
		State.LowerBodyLegs.Reset();
		State.LowerBodyWeight = 0.0f;
		State.bLowerBodyApplied = false;
		AcSetSingleNodeRate(Component, 0.0f);
	}
}

bool UAcCharacterPresentationDomain::ApplyAuthoritativeRuntimeRig(
	uint32 SetupId, uint32 AnimState, uint32 PlaybackAnimId, float PlaybackFrame,
	float PlaybackFramerate, uint32 PlaybackSeq, uint32 PlaybackFlags,
	ASkeletalMeshActor& Actor, FAcActorMirrorState& State)
{
	const uint32 Cmd = AnimState & 0xFFFFu;
	const bool bActivationTransition =
		AcIsActivationCmd(Cmd) && FMath::IsFinite(PlaybackFramerate) &&
		!FMath::IsNearlyZero(PlaybackFramerate);
	// A complete held-part capture is the destination pose, even if the node cursor is parked
	// at its source endpoint. Hold the previous pose when that capture is unavailable.
	if (AcIsActivationCmd(Cmd) && !bActivationTransition &&
		!(State.DisplayRetainedParts.bComplete && State.DisplayRetainedParts.bHeld &&
			State.DisplayRetainedParts.Matches(State.DisplayAnimationCursor.Node)))
	{
		return false;
	}
	// Locomotion uses the same delayed source cursor as other raw nodes. Matching a semantic
	// cycle is not permission to start an unrelated UE clock at phase zero.
	if ((PlaybackFlags & AC_PLAYBACK_VALID) == 0 ||
		(PlaybackAnimId >> 24) != 0x03 || RuntimeSkeletalCache == nullptr)
	{
		return false;
	}
	// The A2e descriptor is stored as (Animation, SetupId, animId) -- the same record family as a motion,
	// so the rig cache resolves it by (SetupId, animId) with no new plumbing (the animId as key never
	// collides with a real motion key: stance<<16|cmd tops out ~0x013C0007).
	USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent();
	USkeletalMesh* RuntimeMesh = nullptr;
	// The actor already presents exactly this (Setup, animId) clip and the
	// cache still binds that mesh to its component, so the full route resolve -- an artifact copy, a
	// representation plan and a candidate build per rig per frame -- would only re-derive the same
	// resident mesh. Any mismatch (a swapped clip, an evicted mesh) takes the full resolve as before.
	// The shortcut also requires the plan inputs not to have moved since this rig was last planned
	// (RuntimePlanEpoch): the full resolve is where a renderer/capability/policy change is observed.
	if (Component != nullptr && State.bAppliedRuntimeAuthoritative &&
		State.AppliedRuntimeSetupId == SetupId && State.AppliedRuntimeKey == PlaybackAnimId &&
		State.AppliedRuntimePlanEpoch == RuntimePlanEpoch)
	{
		USkeletalMesh* Bound = RuntimeSkeletalCache->FindBoundSkeletalMesh(SetupId, PlaybackAnimId);
		if (Bound != nullptr &&
			Component->GetSkeletalMeshAsset() == PresentedRuntimeMesh(SetupId, PlaybackAnimId, Bound))
		{
			RuntimeMesh = Bound;
		}
	}
	if (RuntimeMesh == nullptr)
	{
		RuntimeMesh = ResolveRuntimeSkeletalMesh(SetupId, PlaybackAnimId, nullptr, nullptr);
		if (RuntimeMesh != nullptr)
		{
			State.AppliedRuntimePlanEpoch = RuntimePlanEpoch;
		}
	}
	UAcRuntimeAnimSequence* Sequence = (RuntimeMesh != nullptr && Component != nullptr)
		? RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, PlaybackAnimId) : nullptr;
	if (Sequence == nullptr || Component == nullptr)
	{
		return false;
	}
	const int32 RawParts = Sequence->GetRawPartCount();
	const int32 RigParts = RuntimeMesh->GetRefSkeleton().GetNum() - 1;
	if (RawParts > 0 && RawParts < RigParts && !bPresentingReviewClip)
	{
		const auto& Parts = State.DisplayRetainedParts;
		if (!Parts.bComplete || Parts.LiveParts != uint32(RigParts) ||
			(!Parts.bHeld && Parts.FirstPart != uint32(RawParts)) ||
			!Parts.Matches(State.DisplayAnimationCursor.Node))
		{
			// The untouched stream tracks contain a bind pose, not retail history. Never show
			// those as an authoritative partial clip when its matching suffix is unavailable.
			return false;
		}
	}
	// A same-key cache rebuild (the resident was evicted and built again) yields a new mesh and/or
	// sequence object under the same (Setup, animId); the component must rebind to them, not keep the
	// orphaned pair alive. Compare the objects, not only the keys.
	const UAnimSingleNodeInstance* SingleNode = Cast<UAcRetainedPartAnimInstance>(Component->GetAnimInstance());
	const bool bRebind =
		Component->GetSkeletalMeshAsset() != PresentedRuntimeMesh(SetupId, PlaybackAnimId, RuntimeMesh) ||
		SingleNode == nullptr || SingleNode->GetAnimationAsset() != Sequence;
	if (!State.bAppliedRuntimeAuthoritative || State.AppliedRuntimeSetupId != SetupId ||
		State.AppliedRuntimeKey != PlaybackAnimId || bRebind)
	{
		// New authoritative clip (first entry, or the server switched nodes), or a rebuilt resident:
		// swap mesh + sequence. The
		// per-(Setup,animId) resident owns a self-consistent mesh+skeleton+sequence, so swapping both is
		// always compatible. Keep the followers across the swap
		// (bDestroyFollowers=false) so the equipped armor does not blink out for a frame mid-transition.
		// #7283 (b): a creature drawn along the server's path changes clip with its drawn gait; fade from the pose it
		// had rather than pop. Faithful keeps retail's cut.
		const bool bCrossFade = State.bAppliedRuntimeAuthoritative && State.AppliedRuntimeSetupId == SetupId &&
			!bPresentingReviewClip && AcNativeServerPath::IsEnabled() &&
			(PresentingObjectFlags & (AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER)) == AC_OBJ_IS_CREATURE;
		State.ClipBlendFrom.Reset();
		if (bCrossFade)
		{
			State.ClipBlendFrom = Component->GetBoneSpaceTransforms();
			State.ClipBlendStartSeconds = FPlatformTime::Seconds();
		}
		ResetPartComposition(&Actor, /*bDestroyFollowers=*/false);
		if (!BindRuntimeSkeletalAnimation(*Component, SetupId, PlaybackAnimId, /*bLooping=*/false))
		{
			return false;
		}
		if (bActivationTransition)
		{
			UE_LOG(LogAcCharacter, Log,
				TEXT("runtime activation transition: setup=0x%08X anim=0x%08X frame=%.2f rate=%.2f"),
				SetupId, PlaybackAnimId, PlaybackFrame, PlaybackFramerate);
		}
		State.SetAppliedRuntimeRig(SetupId, PlaybackAnimId, /*bAuthoritative=*/true);
		State.AppliedSurfaceWeatherBlock.Reset();
		State.AuthoritativePositionedFrame.Reset();
	}
	// The retail client owns phase; UE interpolates the original authored keys at the delayed
	// fractional cursor. Keep the sequence clock stopped and avoid reevaluating held poses.
	const float PositionedFrame = PlaybackFrame;
	bool bPartsChanged = false;
	if (!bPresentingReviewClip)
	{
		bPartsChanged = AcApplyRetainedPartPresentation(*Component, State);
	}
	else if (UAcRetainedPartAnimInstance* Instance = Cast<UAcRetainedPartAnimInstance>(Component->GetAnimInstance()))
	{
		// A review clip shows the clip alone; the live overlay comes back with live playback.
		bPartsChanged = Instance->SetRetainedParts(0, {});
		State.AppliedRetainedParts = {};
		State.RetainedPartInstance.Reset();
	}
	float ClipBlendWeight = 0.0f;
	if (!State.ClipBlendFrom.IsEmpty())
	{
		const double Faded = (FPlatformTime::Seconds() - State.ClipBlendStartSeconds) / AcCrowdTuning::GetClipCrossFadeSeconds();
		ClipBlendWeight = Faded < 1.0 ? static_cast<float>(1.0 - FMath::SmoothStep(0.0, 1.0, Faded)) : 0.0f;
		if (ClipBlendWeight <= 0.0f)
		{
			State.ClipBlendFrom.Reset();
		}
		if (UAcRetainedPartAnimInstance* Instance = Cast<UAcRetainedPartAnimInstance>(Component->GetAnimInstance()))
		{
			Instance->SetClipBlend(State.ClipBlendFrom, ClipBlendWeight);
		}
		// The blend moves the pose every frame it runs, and once more to clear it.
		bPartsChanged = true;
	}
	if (!bPresentingReviewClip &&
		ApplyLowerBody(SetupId, *RuntimeMesh, *Component, State, AcRuntimeAuthoritativeAnimFps))
	{
		bPartsChanged = true;
	}
	// A skirt a leg has let go of falls and settles after the body itself holds still.
	if (UAcRetainedPartAnimInstance* Instance = Cast<UAcRetainedPartAnimInstance>(Component->GetAnimInstance()))
	{
		bPartsChanged |= Instance->IsSwinging();
	}
	if (State.AuthoritativePositionedFrame.IsSet() &&
		State.AuthoritativePositionedFrame.GetValue() == PositionedFrame && !bPartsChanged)
	{
		++ProfileAuthoritativeHeld;
		AcSendRestingPose(*Component, State);
	}
	else if (!bPresentingPoseDue && !bPresentingReviewClip && State.AuthoritativePositionedFrame.IsSet())
	{
		// Not due this frame (far or out of view, #4702): keep the last pose, which a new clip never has (its bind
		// resets the positioned frame above). A held-part change forgets the pose, so the next frame shows it.
		++ProfileAuthoritativeDeferred;
		if (bPartsChanged)
		{
			State.AuthoritativePositionedFrame.Reset();
		}
	}
	else
	{
		++ProfileAuthoritativePositioned;
		const float SeqLength = Sequence->GetPlayLength();
		const float Position = FMath::Clamp(PositionedFrame / AcRuntimeAuthoritativeAnimFps,
			0.0f, FMath::Max(0.0f, SeqLength - KINDA_SMALL_NUMBER));
		if (Component->GetSingleNodeInstance() != nullptr)
		{
			Component->SetPosition(Position, /*bFireNotifies=*/false);
			Component->SetPlayRate(0.0f);
		}
		// The caller's first-pose refresh is skipped for this actor (see the continue at the
		// presentation call site), so pose the runtime rig here at the positioned frame.
		Component->TickAnimation(0.0f, false);
		Component->RefreshBoneTransforms();
		AcNotePoseSend(*Component, State);
		State.AuthoritativePositionedFrame = PositionedFrame;
	}
	State.bUsingAuthoritativePlayback = true;
	State.AuthoritativePlaybackDid = PlaybackAnimId;
	State.AuthoritativePlaybackSeq = PlaybackSeq;
	State.bRuntimeSkeletalRig = true;
	return true;
}

// While the opaque portal tunnel covers the world, composing characters may take this much of a frame. A town's crowd
// arrives in the hold's first frames; composing it all as it came took 10-20 ms of each, a visible stutter as the tunnel
// opened (#9240). Once the tunnel starts to give way, on time or at the hold's limit, whatever is left composes at once.
static constexpr double AcHoldComposeBudgetSeconds = 0.003;

bool UAcCharacterPresentationDomain::MaintainRuntimeRigComposition(
	FAcActorMirrorState& State, AActor* Actor, uint32 SetupId,
	const TArray<int32>* SwapIndices, const TArray<int32>* OverrideIndices,
	const TArray<int32>* ShiftIndices, const AcBridgeFrame* Frame, const TArray<uint32>& PalHashes,
	bool bNoDraw, TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges, bool bNativeSource)
{
	// Runtime part swaps hide individual bones, so the leader remains visible with followers.
	// Use this frame's NODRAW state to restore it immediately when source visibility returns.
	// A rig an authored prop claims (an NPC fixture such as a Jojii shrine,
	// AcAuthoredProp::HasSkeletalSource) is hidden by that prop, which owns its visibility.
	if (const ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor))
	{
		if (USkeletalMeshComponent* Leader = SkeletalActor->GetSkeletalMeshComponent();
			Leader != nullptr && !Leader->GetVisibleFlag() && !bNoDraw &&
			!UAcAuthoredPropComponent::ClaimsRestingSource(*Leader))
		{
			Leader->SetVisibility(true, /*bPropagateToChildren=*/false);
		}
	}

	// The previous outfit is still drawn while the new one is built (#9280): keep its own colours too. The new mesh moves
	// the signature below, so it composes in the frame it appears. So does a new character still unseen (#9372).
	if (State.OutfitHeldSinceSeconds != 0.0 || State.OutfitAwaitedSinceSeconds != 0.0)
	{
		return false;
	}

	// Recover the applied rig-cache key from the mesh sentinel. The trailing hex field is the FindCompose
	// key for BOTH runtime routes -- "runtime-skeletal:0xSETUP:0xMOTION" (semantic motion key) AND
	// "runtime-auth:0xSETUP:0xANIMID" (A2e authoritative; the animId is the cache key, cache-domain
	// comment ~1820). Parsing BOTH is essential: an authoritative clip (a stance/gait TRANSITION, cast,
	// or held pose) is a distinct per-(Setup,animId) mesh, so without its key FindCompose returns null and
	// ApplyRuntimeRigComposition early-returns -- skipping follower maintenance, which froze (and before the
	// preserve fix, vanished) the equipped armor for the whole transition while the base rig animated.
	const uint32 RuntimeMotionKey = State.AppliedRuntimeKey;
	// Composition signature: the applied motion key (a locomotion mesh swap clears the component's
	// override array, so composition must re-apply then) folded with the part-swap / override /
	// palette-shift set signatures. Computed identically whether the frame was complete or truncated.
	uint32 ComposeSig = GetTypeHash(RuntimeMotionKey);
	// The presented mesh too: switching between a Setup's Classic rig and its Restored outfit under
	// the same motion key swaps the mesh, which clears the override array just as a key change does.
	if (const ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor))
	{
		if (const USkeletalMeshComponent* Component = SkeletalActor->GetSkeletalMeshComponent())
		{
			ComposeSig = HashCombine(ComposeSig, GetTypeHash(Component->GetSkeletalMeshAsset()));
		}
	}
	ComposeSig = HashCombine(ComposeSig,
		SwapIndices ? AcCharacterPresentationPrivate::PartSwapSetSignature(SetupId, *SwapIndices, Frame) : 0u);
	ComposeSig = HashCombine(ComposeSig,
		OverrideIndices ? AcCharacterPresentationPrivate::OverrideSetSignature(SetupId, *OverrideIndices, Frame) : 0u);
	ComposeSig = FAcCharacterTextureRemaps::PartSignature(PartTextureChanges, ComposeSig);
	// Native publishes a whole object's shifts together. No rows on an overflowed frame could
	// still mean that object's palette did not fit.
	const bool bPaletteTruncatedForObject = (Frame->header.flags & AC_FRAME_PALETTES_TRUNCATED) != 0 &&
		!(bNativeSource && ShiftIndices && !ShiftIndices->IsEmpty());
	// A palette truncated for this object has no rows or a partial subset. Folding a partial list would
	// recompose from it -- EmptyOverrideMaterials drops every prior MID, then only the shifts that fit are
	// reapplied, so the overflowed sections snap to default and flicker as which palettes fit changes frame
	// to frame, and that partial state gets recorded as "good." So:
	//  - truncated frame WITH a prior recolor -> preserve the last sig (no re-apply): keep the recolor
	//    already on the component rather than degrade it to a partial one;
	//  - truncated frame with NO prior recolor (object first seen mid-crowd) -> fall through and apply
	//    whatever DID fit, so it is not left fully default, and remember it as the sticky base;
	//  - COMPLETE frame with shifts -> fold + remember (the authoritative recolor);
	//  - COMPLETE frame with NO shifts -> the dye was genuinely removed (or never present): CLEAR the sticky
	//    sig so the recompose reapplies WITHOUT a recolor and the section reverts to baked default. (Without
	//    this a removed dye stuck forever -- the bug this branch fixes.)
	uint32 PaletteSig = GetTypeHash(SetupId);
	if (bPaletteTruncatedForObject && State.LastRuntimePaletteSig != 0)
	{
		PaletteSig = State.LastRuntimePaletteSig;   // preserve the last recolor across a truncated frame
	}
	else if (ShiftIndices != nullptr)
	{
		for (const int32 Index : *ShiftIndices)
		{
			const AcPalShift& Shift = Frame->pal_shifts[Index];
			const uint32 PaletteHash = PalHashes.IsValidIndex(Shift.palette_index)
				? PalHashes[Shift.palette_index] : 0u;
			PaletteSig ^= HashCombine(GetTypeHash(Shift.part_index), PaletteHash);
		}
		State.LastRuntimePaletteSig = PaletteSig;
	}
	else if (!bPaletteTruncatedForObject)
	{
		State.LastRuntimePaletteSig = 0;   // genuine removal on a complete frame -- drop the sticky recolor
	}
	// else: truncated + null + no prior recolor -- nothing to apply yet; keep the base sig.
	ComposeSig = HashCombine(ComposeSig, PaletteSig);
	// Re-apply when the composition inputs moved, or when a previous apply came back incomplete AND
	// something it waits on has since landed. An incomplete apply whose waits have not moved would
	// re-derive the same partial result, so it is not repeated: the pending part keeps showing the
	// base body exactly as before. A content request it queued is waited on by key: during an arrival
	// a cache commits something every tick, so a revision-only retry recomposed every waiting
	// character every tick (#4502). Anything else falls back to either cache's revision moving.
	const uint64 ContentRevision = RuntimeContentCache != nullptr
		? RuntimeContentCache->GetResidentRevision() : 0u;
	const uint64 SkeletalRevision = RuntimeSkeletalCache != nullptr
		? RuntimeSkeletalCache->GetResidentRevision() : 0u;
	const bool bInputsMoved = !State.AppliedRuntimeComposeSig.IsSet() ||
		State.AppliedRuntimeComposeSig.GetValue() != ComposeSig;
	const bool bRetryIncomplete = AcCharacterPresentationPrivate::ShouldRetryIncompleteComposition(
		State, ContentRevision, SkeletalRevision, [this](uint64 Key)
		{
			return RuntimeContentCache != nullptr &&
				RuntimeContentCache->IsRequestPending(static_cast<uint32>(Key >> 32), static_cast<uint32>(Key));
		});
	const bool bCompose = bInputsMoved || bRetryIncomplete;
	const bool bPaced = bCompose && TeleportGate && TeleportGate->IsHoldingPortalSpaceVisual();
	if (bPaced && HoldComposeSpentSeconds >=
		AcHoldPacing::ScaleSeconds(AcHoldComposeBudgetSeconds, TeleportGate->GetHoldBudgetScale()))
	{
		// Nothing is recorded, so the next frame finds the same work to do.
		return false;
	}
	const double ComposeStartSeconds = bPaced ? FPlatformTime::Seconds() : 0.0;
	ON_SCOPE_EXIT
	{
		if (bPaced)
		{
			HoldComposeSpentSeconds += FPlatformTime::Seconds() - ComposeStartSeconds;
		}
	};
	if (bCompose)
	{
		++ProfileComposeApplies;
		FRuntimeComposeAwait Await;
		ActiveComposeAwait = &Await;
		const bool bComplete = ApplyRuntimeRigComposition(Actor, SetupId, RuntimeMotionKey,
			SwapIndices, OverrideIndices, ShiftIndices, Frame, PalHashes, PartTextureChanges);
		ActiveComposeAwait = nullptr;
		// Recomposition clears and replaces component/follower material overrides; re-wrap them this frame (#8432).
		State.AppliedSurfaceWeatherBlock.Reset();
		State.AppliedRuntimeComposeSig = ComposeSig;
		State.bRuntimeComposeIncomplete = !bComplete;
		// An incomplete apply that named no content key (a compose not yet resident, a refusal) waits
		// for a revision move, as before.
		State.bRuntimeComposeAwaitsRevision = !bComplete && (Await.bRevision || Await.Content.IsEmpty());
		State.bRuntimeComposePolls = !bComplete && Await.bPoll;
		State.RuntimeComposeAwaitedContent = bComplete ? TArray<uint64>() : MoveTemp(Await.Content);
		State.RuntimeComposeContentRevision = ContentRevision;
		State.RuntimeComposeSkeletalRevision = SkeletalRevision;
		if (!bComplete)
		{
			++ProfileComposeIncomplete;
		}
		// Composition hides and shows Part bones, which only reach the render on a bone refresh. A
		// rig this domain poses skips the refresh in its own tick, so do it now rather than wait
		// for the next retail frame.
		if (const ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor))
		{
			if (USkeletalMeshComponent* Component = SkeletalActor->GetSkeletalMeshComponent();
				Component != nullptr && Component->bNoSkeletonUpdate)
			{
				Component->RefreshBoneTransforms();
			}
		}
	}
	// Measure the composed body's colour for authored variant tints (#3192) when the
	// composition moved or an incomplete one was retried (an override's index map may have
	// arrived since). When this object's shifts may be incomplete, keep the last measure
	// until its palette is available again.
	const bool bColorInputsMoved = !State.RuntimeColorSig.IsSet() || State.RuntimeColorSig.GetValue() != ComposeSig;
	if (bColorInputsMoved || bRetryIncomplete || State.bRuntimeColorPending)
	{
		State.bRuntimeColorPending = bPaletteTruncatedForObject;
		if (!bPaletteTruncatedForObject)
		{
			const FAcCharacterTextureRemaps Remaps(*Frame, OverrideIndices, PartTextureChanges);
			AcDomainProfile::FStep Step(TEXT("colour measure"));
			State.RuntimeSlotPalettes = CaptureRuntimeSlotPalettes(SetupId, RuntimeMotionKey, Remaps, ShiftIndices, *Frame);
			State.RuntimePaletteTexels = State.RuntimeSlotPalettes.IsValid()
				? ComputeRuntimePaletteTexels(*State.RuntimeSlotPalettes) : TOptional<TMap<uint16,FLinearColor>>();
			State.RuntimeColorSig = ComposeSig;
			State.RuntimeColorRevision = NextRuntimeColorRevision++;
		}
	}
	return true;
}

bool UAcCharacterPresentationDomain::HoldRuntimeRig(
	uint32 SetupId, ASkeletalMeshActor& Actor, FAcActorMirrorState& State)
{
	USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent();
	if (!Component || !RuntimeSkeletalCache) { return false; }
	// An existing, pinned pair is the best available pose. A new actor or Setup uses the
	// idle (or default-animation) descriptor only as a rig carrier, fixed at its first key until
	// retail data arrives.
	const bool bSameSetup = State.IsRuntimeRigApplied() && State.AppliedRuntimeSetupId == SetupId;
	uint32 Key = bSameSetup ? State.AppliedRuntimeKey : RuntimeCarrierKey(SetupId);
	USkeletalMesh* Mesh = RuntimeSkeletalCache->FindBoundSkeletalMesh(SetupId, Key);
	if (!Mesh)
	{
		Key = RuntimeCarrierKey(SetupId);
		Mesh = ResolveRuntimeSkeletalMesh(SetupId, Key, nullptr, nullptr);
	}
	UAcRuntimeAnimSequence* Sequence = Mesh
		? RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, Key) : nullptr;
	if (!Sequence) { return false; }
	const UAnimSingleNodeInstance* Previous = Component->GetSingleNodeInstance();
	const bool bSamePair = bSameSetup && State.AppliedRuntimeKey == Key &&
		Component->GetSkeletalMeshAsset() == PresentedRuntimeMesh(SetupId, Key, Mesh) &&
		Previous && Previous->GetAnimationAsset() == Sequence;
	const float Position = bSamePair ? Previous->GetCurrentTime() : 0.0f;
	const bool bNeedsPose = !bSamePair || !Cast<UAcRetainedPartAnimInstance>(Component->GetAnimInstance());
	if (!BindRuntimeSkeletalAnimation(*Component, SetupId, Key, false)) { return false; }
	if (!bSamePair)
	{
		ResetPartComposition(&Actor, /*bDestroyFollowers=*/false);
		ClearRuntimeAuthoritativePlayback(Actor, State);
		State.SetAppliedRuntimeRig(SetupId, Key, false);
		State.AppliedRetainedParts = {};
		State.RetainedPartInstance.Reset();
		State.AppliedSurfaceWeatherBlock.Reset();
	}
	Component->SetPlayRate(0.0f);
	Component->AnimationData.SavedPlayRate = 0.0f;
	if (bNeedsPose) { Component->SetPosition(Position, false); }
	const bool bPartsChanged = AcApplyRetainedPartPresentation(*Component, State);
	if (bNeedsPose || bPartsChanged)
	{
		Component->TickAnimation(0.0f, false);
		Component->RefreshBoneTransforms();
		AcNotePoseSend(*Component, State);
	}
	else
	{
		AcSendRestingPose(*Component, State);
	}
	State.bRuntimeSkeletalRig = true;
	return true;
}

void UAcCharacterPresentationDomain::ApplyCommittedCharacterRig(
	uint32 SetupId, uint32 AnimState, uint32 PlaybackAnimId, float PlaybackFrame,
	float PlaybackFramerate, uint32 PlaybackSeq, uint32 PlaybackFlags,
	ASkeletalMeshActor& Actor, FAcActorMirrorState& State)
{
	if (HasRuntimeRig(SetupId))
	{
		if (ApplyAuthoritativeRuntimeRig(SetupId, AnimState, PlaybackAnimId, PlaybackFrame,
			PlaybackFramerate, PlaybackSeq, PlaybackFlags, Actor, State) || HoldRuntimeRig(SetupId, Actor, State))
		{
			return;
		}
	}
	if (State.bRuntimeSkeletalRig || State.IsRuntimeRigApplied())
	{
		ResetCharacterCustomization(&Actor, State);
		State.AppliedRuntimeComposeSig.Reset();
		ClearRuntimeAuthoritativePlayback(Actor, State);
		State.bRuntimeSkeletalRig = false;
		State.ResetAppliedMesh();
		DetachRuntimeSkeletalBinding(Actor);
	}
}
