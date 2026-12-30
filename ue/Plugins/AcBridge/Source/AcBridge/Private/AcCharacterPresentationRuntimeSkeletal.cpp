// Runtime-skeletal route (zero-cook world-art A2a/A2c/A2e) and rendition continuity.
// UAcCharacterPresentationDomain is declared once in the public header and implemented
// across several translation units; this file carries the runtime-skeletal (cookless) rig route and rendition-generation capture/commit. Pure code motion split
// out of AcCharacterPresentationDomain.cpp -- behavior is unchanged.

#include "AcCharacterPresentationDomain.h"
#include "AcCharacterPresentationParticipants.h"
#include "AcCharacterPresentationUtilities.h"
#include "ac_animation_policy.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "AcPartFollowerComponent.h"
#include "AcLegacyViewDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "Animation/Skeleton.h"
#include "Util/AcManifest.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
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

#include <openssl/sha.h>

// Hand-mirrors RuntimeContentArchive.RuntimeSkeletalCorpusDefaultAnimationKey. Stance 0xFFFF is a
// reserved synthetic namespace (never retail-authored), keeping the default looper distinct from idle.
static constexpr uint32 AcRuntimeDefaultAnimationKey = 0xFFFF0004u;

void UAcCharacterPresentationDomain::ConfigureRuntimeSkeletalArchive()
{
	DetachAllRuntimeSkeletalBindings();
	// Skins were built on the outgoing corpus's rigs and against its Local set.
	ResetRestoredCharacters();
	bRuntimeSkeletalReady = false;
	bRuntimeSkeletalProvenanceLocalSet = false;
	RuntimeSkeletalArchivePackContentId.Reset();
	RuntimeSkeletalArchiveSha256.Reset();
	RuntimeSkeletalArchiveRelativePath.Reset();
	RuntimeSkeletalArchiveBytes = 0;
	// Reconfiguring the archive (or its budget, read here) clears any prior runtime retreat so a
	// larger budget or a replaced archive can re-attempt runtime construction. Within a session
	// the budget is fixed, so a budget-driven retreat is otherwise sticky by design (a single
	// one-step retreat), mirroring the setup-mesh route's per-epoch failed-route reset.
	FailedRuntimeSkeletalRoutes.Reset();
	// Re-arm the runtime-policy plan memo too (see HasRuntimeRig / ResolveRuntimeSkeletalMesh): a replaced
	// archive or a changed representation policy can flip a Setup from cooked-planned to runtime-planned.
	RuntimeRigPolicyIneligibleSetups.Reset();
	++RuntimePlanEpoch;  // every steady-state rig re-plans once against the reconfigured corpus
	if (RuntimeSkeletalCache == nullptr)
	{
		return;
	}
	// The gate configures the archive by command line; a live install resolves the conventional
	// loose artifact. The first slice needs no Local-set catalog record for its route.
	FString ArchivePath;
	FString Override;
	// An explicit archive override is trusted as-mounted: it may hold different bytes than the
	// accepted Local set's like-named artifact, so it must never inherit installed-set provenance.
	bool bArchiveOverride = false;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeSkeletalArchive="), Override) &&
		!Override.IsEmpty())
	{
		ArchivePath = Override;
		bArchiveOverride = true;
	}
	else
	{
		// Zero-cook world-art A2a: one consolidated rig corpus holds every renderable Setup's rig,
		// keyed internally by (Setup, Motion) -- superseding the per-(setup,motion) single-slice file.
		ArchivePath = AcUtil::AcLooseArtifactPath(TEXT("runtime-rig-corpus.accontent"));
	}
	if (ArchivePath.IsEmpty())
	{
		return;
	}
	uint64 BudgetBytes = RuntimeSkeletalCache->GetStats().BudgetBytes;
	FString BudgetText;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentBudgetBytes="), BudgetText))
	{
		BudgetBytes = FCString::Strtoui64(*BudgetText, nullptr, 10);
	}
	FString Error;
	if (!RuntimeSkeletalCache->ConfigureArchive(ArchivePath, BudgetBytes, Error))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("ADR0033 runtime skeletal archive rejected: %s"), *Error);
		return;
	}
	// Binding references and pins were detached before reconfiguration. A successful mount now
	// replaces cache work/residency; clear the route-retreat memo for the new corpus too.
	FailedRuntimeSkeletalRoutes.Reset();
	// Milestone C: prefer installed-set provenance -- an accepted Local set that lists the skeletal
	// archive binds the record to the Local content id and the recorded artifact hash, exactly as
	// the setup-mesh representative route does. Absent an accepted Local set (the command-line
	// gate), fall back to self-contained provenance derived from the configured archive file.
	const FString SetRelativePath =
		FString(TEXT("AcAssets/")) + FPaths::GetCleanFilename(ArchivePath);
	const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
	const FMattekarLocalLooseArtifactSnapshot* Artifact =
		bArchiveOverride ? nullptr : Snapshot.FindLooseArtifact(SetRelativePath);
	TArray<uint8> ContentId;
	TArray<uint8> ArtifactSha;
	if (!bArchiveOverride && Snapshot.HasAcceptedLocal() && Artifact != nullptr &&
		Artifact->Bytes != 0 &&
		AcCharacterPresentationPrivate::DecodeSkeletalHexDigest(Snapshot.ContentId, ContentId) &&
		AcCharacterPresentationPrivate::DecodeSkeletalHexDigest(Artifact->Sha256, ArtifactSha))
	{
		RuntimeSkeletalArchivePackContentId = MoveTemp(ContentId);
		RuntimeSkeletalArchiveSha256 = MoveTemp(ArtifactSha);
		RuntimeSkeletalArchiveRelativePath = Artifact->SetRelativePath;
		RuntimeSkeletalArchiveBytes = Artifact->Bytes;
		bRuntimeSkeletalReady = true;
		bRuntimeSkeletalProvenanceLocalSet = true;
		UE_LOG(LogAcCharacter, Log,
			TEXT("ADR0033 runtime skeletal route bound to Local set %s (%s)"),
			*Snapshot.ContentId, *SetRelativePath);
		return;
	}
	TArray<uint8> ArchiveFileBytes;
	if (!FFileHelper::LoadFileToArray(ArchiveFileBytes, *ArchivePath) || ArchiveFileBytes.Num() == 0)
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("ADR0033 runtime skeletal archive unreadable for route provenance: %s"),
			*ArchivePath);
		return;
	}
	uint8 Digest[SHA256_DIGEST_LENGTH] = {};
	SHA256(ArchiveFileBytes.GetData(), static_cast<size_t>(ArchiveFileBytes.Num()), Digest);
	RuntimeSkeletalArchivePackContentId.Append(Digest, SHA256_DIGEST_LENGTH);
	RuntimeSkeletalArchiveSha256.Append(Digest, SHA256_DIGEST_LENGTH);
	RuntimeSkeletalArchiveRelativePath = FPaths::GetCleanFilename(ArchivePath);
	RuntimeSkeletalArchiveBytes = static_cast<uint64>(ArchiveFileBytes.Num());
	bRuntimeSkeletalReady = true;
}

void UAcCharacterPresentationDomain::RegisterSkeletalRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || SkeletalRenditionParticipant.IsValid())
	{
		return;
	}
	TSharedRef<FAcSkeletalRenditionParticipant> Participant =
		MakeShared<FAcSkeletalRenditionParticipant>(*this);
	FString Error;
	if (!RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcCharacter, Error,
			TEXT("runtime skeletal participant registration failed: %s"), *Error);
		return;
	}
	SkeletalRenditionParticipant = Participant;
}

void UAcCharacterPresentationDomain::UnregisterSkeletalRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || !SkeletalRenditionParticipant.IsValid())
	{
		return;
	}
	FString Error;
	if (!RenditionSubsystem->UnregisterParticipant(
		SkeletalRenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("runtime skeletal participant unregister failed: %s"), *Error);
	}
	SkeletalRenditionParticipant.Reset();
}

void UAcCharacterPresentationDomain::ResetRuntimeSkeletalRoutes()
{
	DetachAllRuntimeSkeletalBindings();
	FailedRuntimeSkeletalRoutes.Reset();
	// Re-arm the runtime-policy plan check too: a reconfigure can change the mounted corpus or the Base
	// manifest's representation policy, so a Setup previously planned to cooked may now plan to runtime.
	RuntimeRigPolicyIneligibleSetups.Reset();
}

void UAcCharacterPresentationDomain::RecordFailedRuntimeSkeletalRoute(
	uint32 SetupId, uint32 MotionKey, const FString& RouteId,
	EMattekarRepresentationFallbackReason Reason)
{
	if (!RouteId.IsEmpty())
	{
		// Memo the specific (Setup, Motion) that failed, not the whole Setup: a malformed action clip
		// must not strand the character's idle/walk/run.
		const uint64 Key = (static_cast<uint64>(SetupId) << 32) | MotionKey;
		FailedRuntimeSkeletalRoutes.Add(Key, FRuntimeSkeletalFailedRoute{RouteId, Reason});
	}
	UE_LOG(LogAcCharacter, Warning,
		TEXT("ADR0033 runtime skeletal (0x%08X,0x%08X) fell back to cooked: reason=%d"),
		SetupId, MotionKey, static_cast<int32>(Reason));
}

bool UAcCharacterPresentationDomain::HasRuntimeRig(uint32 SetupId) const
{
	// The Setup must have a rig in the corpus AND the representation policy must actually plan the runtime
	// (cookless) route for it. Gating on corpus presence alone routed every character through the runtime
	// path every frame even when policy plans the cooked rig (the expected not-yet-fully-cookless state) --
	// the resolve then terminated at the plan gate and retreated to cooked, per frame, indefinitely (issue
	// #848). RuntimeRigPolicyIneligibleSetups is the session-stable memo of "policy plans cooked", populated
	// by ResolveRuntimeSkeletalMesh and cleared on a corpus/policy reconfigure; once set, this returns false
	// so the Setup takes the cooked path once and stays. When policy later grants runtime (full-cookless
	// rollout), the memo is never populated and the runtime route activates unchanged.
	return bRuntimeSkeletalReady && RuntimeSkeletalCache != nullptr &&
		RuntimeSkeletalCache->ContainsSkeletalRig(SetupId) &&
		!RuntimeRigPolicyIneligibleSetups.Contains(SetupId);
}

uint32 UAcCharacterPresentationDomain::RuntimeCarrierKey(uint32 SetupId) const
{
	return IsRuntimeDefaultOnlySetup(SetupId) ? AcRuntimeDefaultAnimationKey : RuntimeSkeletalMotionKey;
}

bool UAcCharacterPresentationDomain::IsRuntimeDefaultOnlySetup(uint32 SetupId) const
{
	// A Setup with no motion table bakes no normalized idle, only its Setup.DefaultAnimation loop.
	return HasRuntimeDefaultAnimation(SetupId) &&
		!RuntimeSkeletalCache->ContainsMotion(SetupId, RuntimeSkeletalMotionKey);
}

USkeletalMesh* UAcCharacterPresentationDomain::ResolveRuntimeSkeletalIdleMesh(
	uint32 SetupId, bool* bOutPending)
{
	return ResolveRuntimeSkeletalMesh(SetupId, RuntimeCarrierKey(SetupId), bOutPending, nullptr);
}

void UAcCharacterPresentationDomain::PrepareObservedRuntimeAnimation(
	const AcObject& Object, bool bLocalPlayer)
{
	// Start actual visible demand when retail reports it, giving preparation the display
	// interpolation interval to finish. Binding still uses only the delayed source cursor.
	if ((Object.flags & AC_OBJ_NODRAW) != 0 ||
		(Object.playback_flags & AC_PLAYBACK_VALID) == 0 ||
		(Object.playback_flags & ~(AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC)) != 0 ||
		(Object.playback_anim_id >> 24) != 0x03 ||
		Object.playback_low_frame < 0 || Object.playback_high_frame < Object.playback_low_frame ||
		!FMath::IsFinite(Object.playback_frame) || !FMath::IsFinite(Object.playback_framerate) ||
		Object.playback_frame < Object.playback_low_frame ||
		Object.playback_frame >= static_cast<double>(Object.playback_high_frame) + 1.0 ||
		!HasRuntimeRig(Object.setup_id) ||
		!RuntimeSkeletalCache->ContainsMotion(Object.setup_id, Object.playback_anim_id))
	{
		return;
	}
	RuntimeSkeletalCache->RequestBoundSkeletalMesh(
		Object.setup_id, Object.playback_anim_id, bLocalPlayer);
}

bool UAcCharacterPresentationDomain::BindRuntimeSkeletalIdleMesh(
	USkeletalMeshComponent& Component, uint32 SetupId, uint32 ObjectId)
{
	return BindRuntimeSkeletalAnimation(Component, SetupId, RuntimeCarrierKey(SetupId), true, true, ObjectId);
}

bool UAcCharacterPresentationDomain::BindRuntimeDefaultAnimation(
	USkeletalMeshComponent& Component, uint32 SetupId)
{
	return BindRuntimeSkeletalAnimation(
		Component, SetupId, AcRuntimeDefaultAnimationKey, true, /*bMirroredActor=*/false);
}

bool UAcCharacterPresentationDomain::HasRuntimeDefaultAnimation(uint32 SetupId) const
{
	return HasRuntimeRig(SetupId) && RuntimeSkeletalCache != nullptr &&
		RuntimeSkeletalCache->ContainsMotion(SetupId, AcRuntimeDefaultAnimationKey);
}

UAnimSequence* UAcCharacterPresentationDomain::ResolveRuntimeDefaultAnimation(
	uint32 SetupId, USkeletalMesh*& OutMesh, bool* bOutPending)
{
	OutMesh = nullptr;
	if (bOutPending) { *bOutPending = false; }
	if (!HasRuntimeDefaultAnimation(SetupId))
	{
		return nullptr;
	}
	OutMesh = ResolveRuntimeSkeletalMesh(
		SetupId, AcRuntimeDefaultAnimationKey, bOutPending, nullptr);
	return OutMesh != nullptr && RuntimeSkeletalCache != nullptr
		? RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, AcRuntimeDefaultAnimationKey)
		: nullptr;
}

const UAcRuntimeAnimSequence* UAcCharacterPresentationDomain::FindRuntimeClip(uint32 SetupId, uint32 AnimationId)
{
	if (!RuntimeSkeletalCache || !RuntimeSkeletalCache->ContainsMotion(SetupId, AnimationId) ||
		!ResolveRuntimeSkeletalMesh(SetupId, AnimationId))
	{
		return nullptr;
	}
	const UAcRuntimeAnimSequence* Sequence = RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, AnimationId);
	return Sequence && Sequence->GetSkeleton() ? Sequence : nullptr;
}

bool UAcCharacterPresentationDomain::SampleRuntimeClip(uint32 SetupId, uint32 AnimationId, float Fraction,
	const USkeletalMesh& Mesh, TArray<FTransform>& OutPose)
{
	const UAcRuntimeAnimSequence* Sequence = FindRuntimeClip(SetupId, AnimationId);
	if (!Sequence)
	{
		return false;
	}
	const USkeleton* Skeleton = Sequence->GetSkeleton();
	// The clip's skeleton is shared, so each rig bone is found in it by name.
	const FReferenceSkeleton& ClipBones = Skeleton->GetReferenceSkeleton();
	const FReferenceSkeleton& MeshBones = Mesh.GetRefSkeleton();
	const double Time = FMath::Clamp(Fraction, 0.0f, 1.0f) *
		FMath::Max(0.0, static_cast<double>(Sequence->GetPlayLength()) - UE_KINDA_SMALL_NUMBER);
	OutPose = MeshBones.GetRefBonePose();
	for (int32 Bone = 0; Bone < OutPose.Num(); ++Bone)
	{
		const int32 ClipBone = ClipBones.FindBoneIndex(MeshBones.GetBoneName(Bone));
		if (ClipBone != INDEX_NONE)
		{
			Sequence->GetBoneTransform(OutPose[Bone], FSkeletonPoseBoneIndex(ClipBone), FAnimExtractContext(Time), false);
		}
	}
	return true;
}

USkeletalMesh* UAcCharacterPresentationDomain::ResolveRuntimeSkeletalMesh(
	uint32 SetupId, uint32 MotionKey, bool* bOutPending,
	FMattekarRenditionAssetResolution* OutResolution)
{
	if (bOutPending) { *bOutPending = false; }
	// Zero-cook world-art A2a/A2c: any Setup whose rig is in the mounted corpus resolves, at any baked
	// motion key (A2a used the single normalized idle key; A2c resolves the live anim_state's motion).
	// The returned mesh is a current-turn borrow. A caller that installs it on a component uses the
	// binding helpers, whose pins keep the mesh and sequence resident and charged until replacement.
	if ((SetupId >> 24) != 0x02 || MotionKey == 0 ||
		RenditionSubsystem == nullptr || !SkeletalRenditionParticipant.IsValid() ||
		RuntimeSkeletalCache == nullptr)
	{
		return nullptr;
	}
	if (!bRuntimeSkeletalReady ||
		RuntimeSkeletalArchivePackContentId.Num() != SHA256_DIGEST_LENGTH ||
		RuntimeSkeletalArchiveSha256.Num() != SHA256_DIGEST_LENGTH ||
		!RuntimeSkeletalCache->ContainsSkeletalRig(SetupId))
	{
		return nullptr;  // no rig for this Setup in the corpus -> cooked/placeholder
	}
	// Assemble the corpus artifact from the configured provenance (installed-set or self-contained,
	// decided in ConfigureRuntimeSkeletalArchive) -- shared by every Setup the one corpus carries.
	FMattekarExactArchiveArtifactV1 Artifact;
	Artifact.PackContentId.Append(RuntimeSkeletalArchivePackContentId);
	Artifact.Sha256.Append(RuntimeSkeletalArchiveSha256);
	Artifact.PackRole = static_cast<uint8>(EMattekarRenditionPackRole::Local);
	Artifact.SetRelativePath = RuntimeSkeletalArchiveRelativePath;
	Artifact.Bytes = RuntimeSkeletalArchiveBytes;
	const FRuntimeSkeletalFailedRoute* Failed = FailedRuntimeSkeletalRoutes.Find(
		(static_cast<uint64>(SetupId) << 32) | MotionKey);
	TSet<FString> Unavailable;
	if (Failed) { Unavailable.Add(Failed->RouteId); }
	FMattekarRenditionAssetResolution Resolution;
	if (!RenditionSubsystem->ResolveRuntimeSkeletalMesh(
			SetupId, Artifact,
			SkeletalRenditionParticipant->GetParticipantId(), Resolution,
			Failed ? &Unavailable : nullptr,
			Failed ? Failed->Reason
				: EMattekarRepresentationFallbackReason::TransactionUnavailable))
	{
		return nullptr;
	}
	if (OutResolution) { *OutResolution = Resolution; }
	if (Resolution.PlannedRepresentation != EMattekarRepresentationKind::RuntimeArchive)
	{
		// Cooked or terminal: no cooked skeletal asset is loaded here -- the typed reason on
		// OutResolution is the observable fallback outcome (the object mirror retreats to placeholder).
		// If the plan chose cooked because the Base-manifest representation POLICY plans the cooked rig
		// for this Setup (PolicyCookedOnly), memo the Setup so HasRuntimeRig reports false and the
		// presentation loop stops re-planning + retreating the runtime route every frame (#848). The
		// policy is base-owned and bound at discovery, so it is stable for the whole configure epoch --
		// the same epoch on which this memo (and FailedRuntimeSkeletalRoutes) is reset -- which is why it
		// is safe to latch. Deliberately latch ONLY PolicyCookedOnly: every capability/renderer-derived
		// reason (RendererUnsupported, ParticipantCapabilityMissing, ...) can flip WITHIN a session when a
		// live renderer-setting change republishes the capability snapshot / plan generation (ADR 0033),
		// which this memo does not observe -- latching those would strand a Setup on cooked after the
		// renderer becomes runtime-capable, so they must re-resolve and recover instead. That also means a
		// Setup whose plan is only transiently cooked (capability not yet published during boot) is never
		// wrongly latched; it re-resolves and either presents the runtime rig or latches once policy is the
		// stable reason. Keyed per Setup: the plan is a per-Setup decision (route + policy target key
		// derive from the Setup did), identical across its motions.
		if (Resolution.RuntimeFailureReason ==
				EMattekarRepresentationFallbackReason::PolicyCookedOnly)
		{
			RuntimeRigPolicyIneligibleSetups.Add(SetupId);
		}
		return nullptr;
	}
	USkeletalMesh* Built = RuntimeSkeletalCache->FindBoundSkeletalMesh(SetupId, MotionKey);
	if (Built != nullptr)
	{
		// Resolution is a current-turn borrow. The binding helpers acquire a pin before installing
		// the mesh and sequence on a component, so live objects remain inside cache accounting.
		return Built;
	}
	EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
	FString RequestError;
	// A scenery rig destroyed since this frame's tick (the streamer retires blocks after Character
	// Presentation ticks) can still hold a pin here. Before a budget refusal sends the caller to its
	// static fallback, release the bindings of destroyed components (a cheap weak-key pass) and, if
	// that freed any, retry: the cache retires a pin failure once the pin generation moves.
	bool bFailed = RuntimeSkeletalCache->GetRequestFailure(SetupId, MotionKey, Failure, RequestError);
	if (bFailed && Failure == EAcRuntimeContentRequestFailure::BudgetPressure &&
		ReconcileRuntimeSkeletalBindings(/*bIncludeLocalBindings=*/false))
	{
		bFailed = RuntimeSkeletalCache->GetRequestFailure(SetupId, MotionKey, Failure, RequestError);
	}
	if (bFailed)
	{
		// Only a PERMANENT construction failure sticks in the route memo (it never succeeds, so avoid futile
		// per-frame re-attempts). A RETRYABLE budget/pin failure must NOT be memoized: the cache clears it on
		// a budget/pin generation change, but FailedRuntimeSkeletalRoutes is reset only on a corpus
		// reconfigure -- a sticky memo would strand the route on cooked/placeholder (a cube in zero-cook)
		// long after the clip could rebuild. Return null so the caller re-resolves next tick and recovers.
		if (Failure == EAcRuntimeContentRequestFailure::Construction)
		{
			RecordFailedRuntimeSkeletalRoute(SetupId, MotionKey, Resolution.RepresentationRouteId,
				EMattekarRepresentationFallbackReason::RuntimeConstructionFailure);
		}
		return nullptr;
	}
	// Not resident and not failed: (idempotently) request the build and wait -- the request coalesces
	// if already queued/in-flight for this key, so calling every tick is safe.
	bool bRequested = RuntimeSkeletalCache->RequestBoundSkeletalMesh(SetupId, MotionKey);
	if (!bRequested &&
		RuntimeSkeletalCache->GetRequestFailure(SetupId, MotionKey, Failure, RequestError) &&
		Failure == EAcRuntimeContentRequestFailure::BudgetPressure &&
		ReconcileRuntimeSkeletalBindings(/*bIncludeLocalBindings=*/false))
	{
		bRequested = RuntimeSkeletalCache->RequestBoundSkeletalMesh(SetupId, MotionKey);
	}
	if (!bRequested)
	{
		// False is a transient queue-full (Failure == None) or a current failure. Same rule: memoize only a
		// permanent construction failure; a queue-full or budget/pin failure is retryable, so return null
		// without a sticky memo and re-resolve next tick.
		RuntimeSkeletalCache->GetRequestFailure(SetupId, MotionKey, Failure, RequestError);
		if (Failure == EAcRuntimeContentRequestFailure::Construction)
		{
			RecordFailedRuntimeSkeletalRoute(SetupId, MotionKey, Resolution.RepresentationRouteId,
				EMattekarRepresentationFallbackReason::RuntimeConstructionFailure);
		}
		return nullptr;
	}
	if (bOutPending) { *bOutPending = true; }
	return nullptr;
}

void UAcCharacterPresentationDomain::CountRuntimeRigBindings(int32& OutTotal, int32& OutRaw) const
{
	OutTotal = 0;
	OutRaw = 0;
	for (const TPair<uint32, FAcActorMirrorState>& Pair : PresentationStates)
	{
		const FAcActorMirrorState& State = Pair.Value;
		if (State.bRuntimeSkeletalRig && State.IsRuntimeRigApplied())
		{
			++OutTotal;
			if (State.bAppliedRuntimeAuthoritative) { ++OutRaw; }
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcCharacterPresentationDomain::ApplyRuntimeSkeletalRigForProof(
	ASkeletalMeshActor& Actor, USkeletalMesh*& OutAppliedMesh)
{
	OutAppliedMesh = nullptr;
	// Exercise the production first-sight fallback: an idle rig held until source data arrives.
	FAcActorMirrorState State;
	ApplyCommittedCharacterRig(RuntimeSkeletalSetupId, 0u, 0u, 0.0f, 0.0f, 0u, 0u, Actor, State);
	if (USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent())
	{
		OutAppliedMesh = Component->GetSkeletalMeshAsset();
	}
	return State.bRuntimeSkeletalRig;
}
#endif

void UAcCharacterPresentationDomain::CommitRenditionGeneration(
	uint64 Generation)
{
	PresentationGeneration = FMath::Max<uint64>(Generation, 1);
	++RuntimePlanEpoch;  // a committed rendition change re-plans every runtime rig once
}
