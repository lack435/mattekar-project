#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcObjectMirror.h"
#include "AcAssetLibrary.h"
#include "AcPresentationFrame.h"
#include "Math/Range.h"
#include "Misc/SecureHash.h"
#include "UObject/ObjectKey.h"
#include "AcCharacterPresentationDomain.generated.h"

class UAcAssetLibrary;
class UAcCreaturePilotSetComponent;
class UAcBridgeSubsystem;
class UAcWorldStreamer;
class UAcLegacyViewDomain;
class ASkeletalMeshActor;
class UMeshComponent;
class UMattekarRenditionSubsystem;
class IMattekarRenditionParticipant;
class UAcRuntimeSkeletalCacheDomain;
class UAcRuntimeContentCacheDomain;
class FAcSkeletalRenditionParticipant;
class FAcCreaturePilotPayloadLoads;
class UAnimSequence;
class USkeletalMesh;
class UTexture2D;
class USkeletalMeshComponent;
class UAcRuntimeAnimSequence;
class FAcCharacterTextureRemaps;
namespace AcCore { struct FTextureMapChange; }
struct FMattekarRenditionAssetResolution;
struct FAcRuntimeSkeletalBoundsBasis;
enum class EAcRestoredOutfitResult : uint8;
// AcBridge public headers forward-declare MattekarRendition types; the .cpp includes them.
enum class EMattekarRepresentationFallbackReason : uint8;

struct FCharacterEffectBindingV1
{
	FPresentationSourceEpochV1 SourceEpoch;
	uint64 ObjectEpoch = 0;
	uint64 ActorHostGeneration = 0;
	uint64 PresentationGeneration = 0;
	uint32 ObjectId = 0;
	uint32 SetupId = 0;
	TWeakObjectPtr<AActor> Root;
	TArray<TWeakObjectPtr<UMeshComponent>> MeshComponents;
};

/** ADR 0029 P1 confidence carried by the source-pose snow-contact publication. */
enum class ELegacySnowContactConfidenceV1 : uint8
{
	LegacySourceBone,
	LegacyNominalFoot,
	Invalid,
};

/**
 * Immutable legacy-equivalent source-pose observation published by CharacterPresentation.
 * Positions are absolute UE centimeters (world-origin rebases do not change them). The
 * publication deliberately contains no rendition, retarget, IK, cloth, or secondary-motion
 * result; future character renditions must preserve this source-pose provider unchanged.
 */
struct FLegacySnowBoneContactFrameV1
{
	FPresentationSourceEpochV1 SourceEpoch;
	uint64 ObjectEpoch = 0;
	uint64 SourceFrameIndex = 0;
	uint64 PoseGeneration = 0;
	uint32 ObjectId = 0;
	FVector LeftFootAbsoluteCm = FVector::ZeroVector;
	FVector RightFootAbsoluteCm = FVector::ZeroVector;
	FVector LeftKneeAbsoluteCm = FVector::ZeroVector;
	FVector RightKneeAbsoluteCm = FVector::ZeroVector;
	ELegacySnowContactConfidenceV1 Confidence = ELegacySnowContactConfidenceV1::Invalid;
	bool bValid = false;
};

/**
 * Sole owner of animated render components, source-driven pose, body/equipment
 * composition, customization materials, and the producer visual-event cursor.
 */
UCLASS()
class ACBRIDGE_API UAcCharacterPresentationDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	/** False while a known character in this landblock waits on its Restored outfit (pieces rounding or the
	 *  build allowance spent) or on its composition, so portal space holds until it can arrive complete. */
	bool AreRestoredOutfitsReady(uint32 LandblockWord) const
	{
		return !PendingRestoredLandblocks.Contains(static_cast<uint16>(LandblockWord & 0xFFFFu));
	}
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }
	void OnWorldPresentationHibernated() override;
	bool HasCreatureReplacement(uint32 SetupId) const;
	bool IsCreatureReplacementRemastered() const { return bCreatureReplacementRemastered; }
	/** Last complete client appearance of a corpse on a registered setup (#1526), or null. */
	const FSHAHash* FindCorpseAppearance(uint32 ObjectId) const
	{
		const FCorpseAppearanceV1* Found = CorpseAppearances.Find(ObjectId);
		return Found ? &Found->Appearance : nullptr;
	}

	const FLegacySnowBoneContactFrameV1& GetLegacySnowBoneContactFrame() const
	{
		return LegacySnowBoneContactFrame;
	}
	bool GetEffectBinding(uint32 ObjectId, FCharacterEffectBindingV1& OutBinding) const;
	bool GetAuthorizedScriptEffectMeshPath(uint32 GfxId, FString& OutPath) const;
	const TMap<uint32, FAcActorMirrorState>& GetPresentationStates() const
	{
		return PresentationStates;
	}
	/** Apparent linear colour of a runtime-rig creature as currently composed (#3192), over the
	 *  retail palette ranges (half-open) that paint one feature, or the whole body when Ranges is
	 *  empty; unset when nothing is measured there. Where no drawn texel paints the ranges, OwnedParts (the
	 *  parts a replacement models itself, its parts.json) are measured by their own live palettes there: the
	 *  Lugian's horned helm head paints its steel only on the part it swaps in. */
	TOptional<FLinearColor> FindRuntimeColorMean(uint32 ObjectId, TConstArrayView<TRange<int32>> Ranges = {},
		TConstArrayView<int32> OwnedParts = {}) const;
	/** Changes whenever the colour FindRuntimeColorMean measures for ObjectId may have: a reader recomputes only then.
	 *  0 before any measure. */
	uint32 GetRuntimeColorRevision(uint32 ObjectId) const;
	/** The per-bone boxes of a Restored outfit mesh, or null for any other mesh (#3499: cursor
	 *  picking's tight shape for a Restored character). Non-owning, current game-thread turn only. */
	const FAcRuntimeSkeletalBoundsBasis* FindRestoredBoundsBasis(const USkeletalMesh& Mesh) const;
	/** The composition of the Restored outfit Mesh is, or null for any other mesh: a remastered creature reads its worn
	 *  layers from it (ADR 0056 section 4). Non-owning, current game-thread turn only. */
	const struct FAcRestoredOutfitCompose* FindRestoredOutfit(const USkeletalMesh& Mesh) const;
	/** Whether a remastered creature may draw for ObjectId over its mirrored DriverMesh (ADR 0056 section 4): the object
	 *  swaps no part, or DriverMesh is a Restored outfit whose garments and pieces replace every part it swaps. A creature
	 *  whose clothing has no remaster keeps its Local rendition. */
	bool AllowsRemasteredCreature(uint32 ObjectId, const USkeletalMesh* DriverMesh) const;
	/** The GfxObj each Local part of ObjectId swaps in, indexed by part (zero where nothing is swapped); empty when none. */
	TConstArrayView<uint32> FindSwappedParts(uint32 ObjectId) const;
	/** The texture ObjectId draws in place of Texture: its clothing's swap, or Texture itself when it swaps none; unset
	 *  until a frame with complete texture overrides has been seen (a remastered creature's face, faces.json). */
	TOptional<uint32> FindDrawnTexture(uint32 ObjectId, uint32 Texture) const;
	/** Read the worn registrations and payloads again and rebuild every outfit (ac.WornReload): an audition change,
	 *  or a payload rebuilt in its own folder, shows without restarting Play. */
	void ReloadWornClothing();
	/** Record, in each garment's payload directory, the retail part widths it covers on SetupId's body: the reference
	 *  that widens it on broader bodies (ac.WornWriteWidths, #4892). */
	void WriteWornWidths(uint32 SetupId);
	/** One palette-indexed material slot of a runtime rig as currently composed: its index map (the
	 *  override target's when retextured) and the colours (ARGB) it draws them in. */
	using FPaintedSlotVisitor = TFunctionRef<void(int32 Slot, const struct FAcRuntimePaletteIndexMap& Map,
		TConstArrayView<uint32> Colors, bool bClipmap)>;
	/** Visit ObjectId's palette-indexed slots (#3240). The maps are valid for this call only. False when
	 *  nothing is measured yet; OutSignature identifies the paint, whatever the motion. */
	bool ForEachRuntimePaintedSlot(uint32 ObjectId, FPaintedSlotVisitor Visitor, uint32& OutSignature);
	/** A retail clip a review tool forces on one creature in place of its live playback. */
	struct FAcReviewClip
	{
		uint32 AnimId = 0;
		/** Raw frame at the baked 30 fps; the tool owns the clock. */
		float Frame = 0;
		/** The frame most recently posed on the Local rig for this animation. */
		TOptional<float> PosedFrame;
		bool IsRequestedFramePosed() const { return PosedFrame.IsSet() && PosedFrame.GetValue() == Frame; }
		/** Any clip of this override reached the actor, so clearing must release it. */
		bool bEverPosed = false;
		float FrameCount = 0;
		/** Fewer than the rig's parts: the untouched tracks show the bind pose. */
		int32 ClipParts = 0;
		int32 RigParts = 0;
	};
	/** Present ObjectId's runtime rig on retail clip AnimId (an 0x03 id) at Frame until cleared;
	 *  the client keeps simulating, only presentation changes. Missing clips load and hold. */
	void SetReviewClip(uint32 ObjectId, uint32 AnimId, float Frame);
	void ClearReviewClip(uint32 ObjectId)
	{
		FAcReviewClip Removed;
		if (ReviewClips.RemoveAndCopyValue(ObjectId, Removed) && Removed.bEverPosed) { ReleasedReviewClips.Add(ObjectId); }
	}
	const FAcReviewClip* FindReviewClip(uint32 ObjectId) const { return ReviewClips.Find(ObjectId); }
	// Counts bound raw clips separately from initial fallback rigs. Includes held poses;
	// this is residency telemetry, not evidence that a cursor is currently advancing.
	void CountRuntimeRigBindings(int32& OutTotal, int32& OutRaw) const;
	/** Last raw clip actually posed, including a pose held across missing source samples.
	 * Returns false for an initial rig carrier or a detached rig. */
	bool GetAppliedPlayback(uint32 ObjectId, uint32& OutAnimationId, uint32& OutGeneration) const
	{
		const FAcActorMirrorState* State = PresentationStates.Find(ObjectId);
		if (!State || !State->bRuntimeSkeletalRig || !State->bUsingAuthoritativePlayback)
		{
			return false;
		}
		OutAnimationId = State->AuthoritativePlaybackDid;
		OutGeneration = State->AuthoritativePlaybackSeq;
		return true;
	}
	void RefreshSurfaceWeatherMaterials(UAcWorldStreamer& Streamer);
	bool SetDynamicSurfaceSnowHistory(uint32 ObjectId, float History, uint8 Mode,
		bool bSheltered = false, bool bLandblockHasCoverageHeight = true);
	void ClearDynamicSurfaceSnowHistory();
	void SetDynamicSurfaceWeatherEnabled(bool bEnabled);
	/** Dress a preview's actor. bCharacter: it is a character's body, which then draws the outfit the world would draw it
	 *  in (PresentedRuntimeMesh). HeldPlacementId as the actor was spawned with (SpawnPreWorldPreviewActor). False while
	 *  anything it needs is on its way: the actor keeps what it shows, so ask again. */
	bool ApplyPreviewComposition(
		AActor* Actor, uint32 SetupId,
		const TArray<AcPartSwap>& PartSwaps,
		const TArray<AcTextureOverride>& TextureOverrides,
		const TArray<AcPalShift>& PaletteShifts,
		const TArray<AcPalette>& Palettes,
		TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges = {}, uint32 WeenieClassId = 0,
		bool bCharacter = false, TOptional<uint32> HeldPlacementId = {});
	/** Moves when a dressed preview body may draw otherwise with nothing of its own changed: a presentation setting, or
	 *  the outfits read again. */
	uint32 GetPreviewBodyRevision() const;

	/**
	 * ADR 0033 P3: resolve the runtime-or-cooked route for the fixed (Setup, Motion) skeletal
	 * slice and, on the runtime route, borrow a resident USkeletalMesh with a real evaluatable
	 * UAnimSequence. Binding helpers pin installed objects. Returns null with *bOutPending true while the worker
	 * build is in flight; returns null (not pending) when the route retreats to cooked -- the
	 * typed reason lands in OutResolution and the cooked skeletal asset itself is not loaded by
	 * this first slice. Motions/Setups outside the slice are rejected.
	 */
	USkeletalMesh* ResolveRuntimeSkeletalMesh(
		uint32 SetupId, uint32 MotionKey, bool* bOutPending = nullptr,
		FMattekarRenditionAssetResolution* OutResolution = nullptr);
	// Zero-cook world-art A2a: true when the mounted rig corpus carries a runtime rig for this Setup --
	// the object mirror routes such a character to the runtime skeletal path with no cooked asset.
	bool HasRuntimeRig(uint32 SetupId) const;
	// Resolve the runtime rig mesh at the normalized idle key (the object mirror's spawn entry): returns
	// null with *bOutPending true while the worker build is in flight, null (not pending) on retreat.
	USkeletalMesh* ResolveRuntimeSkeletalIdleMesh(uint32 SetupId, bool* bOutPending = nullptr);
	/** Pin and bind the resident idle for a mirrored actor, including before component registration. */
	bool BindRuntimeSkeletalIdleMesh(USkeletalMeshComponent& Component, uint32 SetupId, uint32 ObjectId);
	/** True only for a runtime rig carrying the reserved Setup.DefaultAnimation loop. World-streamed
	 *  placements use this to leave ordinary scenery in HISM batches and route the sparse ambient loopers. */
	bool HasRuntimeDefaultAnimation(uint32 SetupId) const;
	/** True for a runtime rig with no normalized idle (a Setup with no motion table): its default animation
	 *  carries the rig for a live mirrored object, which follows retail's published cursor (#3380). */
	bool IsRuntimeDefaultOnlySetup(uint32 SetupId) const;
	/** Resolve the default-animation sequence and its compatible shared rig mesh. Returns null with
	 *  *bOutPending true while the worker build is in flight, or null-not-pending on terminal fallback. */
	UAnimSequence* ResolveRuntimeDefaultAnimation(
		uint32 SetupId, USkeletalMesh*& OutMesh, bool* bOutPending = nullptr);
	/**
	 * The pose of a raw retail clip for a rig of SetupId that shows Mesh, by mesh bone index, Fraction (0 to 1) of the way
	 * through it. False while the clip loads, which this asks for, and for one the setup does not have.
	 */
	bool SampleRuntimeClip(uint32 SetupId, uint32 AnimationId, float Fraction, const USkeletalMesh& Mesh,
		TArray<FTransform>& OutPose);
	/** Asks for such a clip, or keeps it loaded, without a pose; false while it loads. */
	bool LoadRuntimeClip(uint32 SetupId, uint32 AnimationId) { return FindRuntimeClip(SetupId, AnimationId) != nullptr; }
	/** Pin and bind resident default-animation scenery, including before component registration. */
	bool BindRuntimeDefaultAnimation(USkeletalMeshComponent& Component, uint32 SetupId);
	/** Unbind every rig on a streamed actor being retired, releasing its pins before the time-sliced
	 *  destruction. Call once its components are unregistered. */
	void ReleaseRetiredActorBindings(AActor& Actor);
#if WITH_DEV_AUTOMATION_TESTS
	/** Harness-only: true when the runtime-skeletal route bound its provenance to an accepted
	 *  Local set (installed-set, Milestone C) rather than the self-contained command-line archive. */
	bool IsRuntimeSkeletalProvenanceLocalSet() const { return bRuntimeSkeletalProvenanceLocalSet; }
	/**
	 * Harness-only: run the real live-presentation entry point (ApplyCommittedCharacterRig) for the
	 * runtime-skeletal slice against a caller-owned actor and report whether the runtime rig was
	 * applied and which USkeletalMesh landed on the component. Lets the packaged proof verify the
	 * production caller, not just the resolver, without a live AC client.
	 */
	bool ApplyRuntimeSkeletalRigForProof(
		ASkeletalMeshActor& Actor, USkeletalMesh*& OutAppliedMesh);
#endif

	/** Visit every mirrored character's presented skeletal mesh component (its Classic rig or Restored outfit) and the
	 *  object it presents: what the character LOD budget places beside the remastered creatures (#4534). */
	void ForEachPresentedCharacter(TFunctionRef<void(USkeletalMeshComponent& Component, uint32 ObjectId)> Visit) const;

	/** Whether a character is posed every frame whatever its distance or visibility (#4702): the local player and the
	 *  player's selected target. */
	bool IsAlwaysFullyPosed(uint32 ObjectId) const;

private:
	/** A raw retail clip bound to the rig of SetupId, asked for if it is not loaded; null until then. */
	const UAcRuntimeAnimSequence* FindRuntimeClip(uint32 SetupId, uint32 AnimationId);
	friend class FAcSkeletalRenditionParticipant;
	friend class FAcRuntimeSkeletalActivePinsTest;
	friend class FAcDefaultAnimatedPlacementTest;
	friend class FAcRetainedPartComponentTest;
	friend class FAcEmptyPartSwapCompositionTest;
	friend class FAcPartTextureRemapCompositionTest;
	friend class FAcCorpseAppearanceCacheTest;
	friend class FAcCustomizationIndexTest;
	friend class FAcKeptOutfitTest;
	friend class FAcCreatureReplacementTickTest;
	friend class FAcCharacterAttachmentTest;
	friend class FAcRuntimeSkeletalObservedDemandTest;
	friend class FAcMirroredStaticWeatherTest;
	friend class FAcActorSnowShelterTest;
	friend class FAcTranslucentActorWeatherTest;
	void SeatAttachments(const FAcCoherentPresentationFrameV1& Presentation);
	void PrepareObservedRuntimeAnimation(const AcObject& Object, bool bLocalPlayer);
	void LoadCreatureReplacements();
	/** Once a frame: forgets payload reads no registration has asked for within the release window (#4776), grants Near
	 *  under the budget and starts queued reads (ADR 0057 phase 3). */
	void UpdateCreaturePayloads();
	void ClearCreatureReplacements();
	/** Once a frame: a registration ticks only while the frame holds an object of its setup, or it still has a creature
	 *  or a payload to look after. Runs before actor components' late tick, so a creature binds the frame it arrives. */
	void UpdateCreatureReplacementTicks(const FAcCoherentPresentationFrameV1& Presentation);
	/** By AcCreaturePilotRegistrationKey; each component sits on a host actor of its own. */
	TMap<uint64,TWeakObjectPtr<UAcCreaturePilotSetComponent>> CreatureReplacements;
	/** The payload loader every registration shares: each payload loads on first sight and once for all rows naming
	 *  it (#4776). Fresh for each registration pass, so a directory that failed is tried again after a re-register. */
	TSharedPtr<FAcCreaturePilotPayloadLoads> CreaturePayloads;
	// A corpse's identity is the ObjDesc the server copied from its creature. It is
	// qualified by the object's lifetime epoch, so a reused id never inherits a digest;
	// the key is a cheap per-frame summary so the SHA-1 over palettes reruns on change.
	struct FCorpseAppearanceV1
	{
		uint64 ObjectEpoch = 0;
		uint32 Key = 0;
		FSHAHash Appearance;
	};
	TMap<uint32,FCorpseAppearanceV1> CorpseAppearances;
	void RefreshCorpseAppearances(const struct AcBridgeFrame& Frame, const FAcCoherentPresentationFrameV1& Presentation);
	bool bCreatureReplacementsLoaded = false;
	bool bCreatureReplacementRemastered = false;
	bool bCreatureRenditionCommitted = false;
	/** The Characters request committed at the rendition fence (an EMattekarRenditionChoiceV1);
	 *  before the first commit the bootstrap status snapshot answers (issue #2718). */
	uint8 CommittedCharactersRequest = 0;
	/** The mirrored object whose rig is being applied, scoped by ApplyCommittedCharacterRigSteady.
	 *  0 (a preview, a test pose) always presents the Classic rig. */
	uint32 PresentingObjectId = 0;
	TConstArrayView<AcCore::FTextureMapChange> PresentingPartTextureChanges;
	/** That object's cell (landblock in the high word), AcObjectFlags and weenie class, scoped with it. */
	uint32 PresentingCellId = 0;
	uint32 PresentingObjectFlags = 0;
	uint32 PresentingWeenieClassId = 0;
	/** The outfit that object draws now, which it keeps while the one it changed into is built (#9280); null when it has
	 *  none or has kept it too long. Set and cleared by ApplyCommittedCharacterRigSteady, as is whether it was kept. */
	USkeletalMesh* PresentingHeldOutfit = nullptr;
	bool bPresentedHeldOutfit = false;
	/** That object's last answer of PresentedRuntimeMesh (FAcActorMirrorState::PresentedOutfit); null with no object. */
	struct FAcPresentedOutfit* PresentingOutfitMemo = nullptr;
	/** That object's outfit is being put together off the game thread, or what it draws with is still being read. */
	bool bPresentingOutfitBuilding = false;
	/** That object can wait for its palette records (#9434): it is still unseen, or keeps the outfit it draws. */
	bool bPresentingMayAwaitPalettes = false;
	/** That object has not been drawn yet. */
	bool bPresentingUnseen = false;
	/** FAcActorMirrorState::bOutfitAwaitedPieces of that object. */
	bool bPresentingAwaitedPieces = false;
	/** Its outfit's joint table or pieces were still being read this frame. */
	bool bPresentingReadsInputs = false;
	/** When this frame's short wait for new characters' records ends (WaitForPresentingReads), and which frame that is. */
	double ReadWaitEndSeconds = 0.0;
	uint64 ReadWaitFrame = 0;
	/** Give a worker reading an unseen character's records a moment, so on a fast disk it still appears in the frame it
	 *  comes into view. False once this frame's time for that is spent. */
	bool WaitForPresentingReads();
	/** Objects this domain keeps unseen while a new character's first outfit is put together: the character and what it
	 *  holds (#9372). */
	TSet<uint32> HiddenForOutfit;
	void HideCharactersAwaitingOutfits(const struct FAcCoherentPresentationFrameV1& Presentation);
	void EnsureRestoredOutfits();
	/** Whether characters of this Setup draw Restored outfits now, under the settings and the plan. */
	bool DrawsRestoredOutfits(uint32 SetupId);
	/** A character's outfit for the GfxObj it swaps on each part (null or 0: the Setup's own) and what it draws them in:
	 *  UAcRestoredOutfits::FindOrBuild, for the world and the previews alike. */
	EAcRestoredOutfitResult FindOutfit(uint32 SetupId, const struct FAcRuntimeSkeletalCompose& Compose,
		USkeletalMesh& RigidMesh, const TArray<uint32>* SwapGfx, const TMap<uint32, uint32>* Retarget,
		TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges,
		TFunctionRef<TConstArrayView<uint32>(int32 Part)> PaletteFor, USkeletalMesh*& OutOutfit);
	/** Give a preview's rig the body the world would draw, its clip running on. False while that is being put together. */
	bool PresentPreviewBody(USkeletalMeshComponent& Component, uint32 SetupId, const struct AcBridgeFrame& Frame,
		TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges);
	/** The presenting object's texture overrides; null while they are unknown. */
	const TMap<uint32, uint32>* FindPresentingRetarget() const;
	/** The palette the presenting object's part draws with, empty for none; the last one known while the frame leaves
	 *  palettes out. */
	TConstArrayView<uint32> FindPresentingPalette(int32 Part);
	/** A hash of every palette the presenting object draws with in this frame, on which part, and whether the frame left palettes out. */
	uint32 GetPresentingPaletteSignature() const;
	/** Start the reads the presenting object's outfit will need while its rig is still loading (#9434). */
	void PrefetchPresentingOutfit(uint32 SetupId);
	/** Whether the palette records the presenting object's colours are composed from are in; asks for those that are not. */
	bool ArePresentingPalettesRead(
		TConstArrayView<struct FAcRuntimePaletteIndexMap> IndexMaps, const class FAcCharacterTextureRemaps& Remaps);
	TMap<uint32, FAcReviewClip> ReviewClips;
	/** Cleared overrides whose actor still carries the review clip; the next apply drops it so a
	 *  source-cursor gap holds the live rig rather than the review pose. */
	TSet<uint32> ReleasedReviewClips;
	/** Scoped while a review clip is applied: no live retained-part overlay, partial clips allowed. */
	bool bPresentingReviewClip = false;
	/** Scoped by ApplyCommittedCharacterRigSteady: false when this frame may keep the character's last pose (#4702). */
	bool bPresentingPoseDue = true;
	/** Whether the character presented by Actor re-poses this frame (#4702), by its level of detail (the crowd budget's,
	 *  else its screen size's) and whether it was drawn lately, as remastered creatures are posed. */
	bool IsPoseDue(uint32 ObjectId, const ASkeletalMeshActor& Actor) const;
	void RefreshPoseView(const FAcFrameContextV2& Ctx);
	/** This tick's player and view, read once at the top of TickDomain for IsPoseDue. */
	uint32 PosePlayerGuid = 0;
	bool bPoseViewValid = false;
	FVector PoseViewLocation{FVector::ZeroVector};
	double PoseScreenMultiple = 0.0;
	/** The player's selected target (0 none), read from the bridge's selection block each tick. */
	uint32 SelectedObjectId = 0;
	uint32 SelectionLastSeq = 0;
	/** Landblocks with a Restored outfit still rounding or waiting to build this tick (issue #2722);
	 *  rebuilt on each complete frame before presentation (an incomplete frame keeps the last),
	 *  read by the teleport gate after it (ADR 0010 order). */
	TSet<uint16> PendingRestoredLandblocks;
	/** Time this tick spent composing characters while the portal tunnel covers the world. */
	double HoldComposeSpentSeconds = 0.0;

	// Restored Characters (issue #2722). Gated per object on Characters resolving to a Local Restored
	// provider for the Setup: a character or creature with a joint table presents an outfit of
	// Restored pieces for whatever the client resolved each part to. It rides the Classic rig's
	// USkeleton, so the same sequences and pose stream drive it.
	/** The mesh to present for a resident Classic rig: its Restored outfit when the gate passes,
	 *  else RigidMesh itself. Null in, null out. */
	USkeletalMesh* PresentedRuntimeMesh(uint32 SetupId, uint32 MotionKey, USkeletalMesh* RigidMesh);
	bool ResolvesToRestored(uint32 SetupId);
	uint8 CurrentCharactersRequest() const;
	void ResetRestoredCharacters();
	/** Out of the world: start reading the worn garments' payloads off the game thread (Characters Remastered). */
	void PrewarmWornGarments();
	struct FRestoredResolution
	{
		uint64 PlanEpoch = 0;
		uint8 Request = 0;
		bool bRestored = false;
	};
	TMap<uint32, FRestoredResolution> RestoredResolutions;
	/** Compose a presented Restored outfit: texture overrides and palette shifts on its own slots,
	 *  no part-swap followers (every part is already in the outfit), every bone shown. */
	bool ApplyRestoredOutfitComposition(USkeletalMeshComponent& Component,
		const struct FAcRestoredOutfitCompose& Outfit, AActor& Actor, const FAcCharacterTextureRemaps& Remaps,
		const TArray<int32>* ShiftIdx, const struct AcBridgeFrame& Frame, const TArray<uint32>& PalHashes);
	void ConfigureRuntimeSkeletalArchive();
	void RegisterSkeletalRenditionParticipant();
	void UnregisterSkeletalRenditionParticipant();
	// Detach runtime bindings and clear the per-Setup route-retreat memo.
	void ResetRuntimeSkeletalRoutes();
	bool BindRuntimeSkeletalAnimation(
		USkeletalMeshComponent& Component, uint32 SetupId, uint32 MotionKey, bool bLooping,
		bool bMirroredActor = true, uint32 ObjectId = 0);
	/** Draw another body on the bound rig's own skeleton (its Restored outfit, or the Classic rig again): its clip and
	 *  what hangs on its bones go on. */
	void SwapRuntimeBody(USkeletalMeshComponent& Component, USkeletalMesh& Body);
	void DetachRuntimeSkeletalBinding(USkeletalMeshComponent& Component);
	void DetachRuntimeSkeletalBinding(ASkeletalMeshActor& Actor);
	void DetachAllRuntimeSkeletalBindings(const AActor* PreservedPreview = nullptr);
	/**
	 * Releases bindings whose component is gone, retired or no longer shows the bound rig. Without
	 * bIncludeLocalBindings a local binding (default-animated scenery, thousands of them) is
	 * released only once its component is gone; the full check of a live one runs on a slower
	 * cadence. True when any binding was released.
	 */
	bool ReconcileRuntimeSkeletalBindings(bool bIncludeLocalBindings = true);
	void RecordFailedRuntimeSkeletalRoute(
		uint32 SetupId, uint32 MotionKey, const FString& RouteId,
		EMattekarRepresentationFallbackReason Reason);
	void CommitRenditionGeneration(uint64 Generation);

	// Mirrored runtime rigs consume retail cursors and retained poses. Missing data holds.
	void ApplyCommittedCharacterRig(uint32 SetupId, uint32 AnimState,
		uint32 PlaybackAnimId, float PlaybackFrame, float PlaybackFramerate,
		uint32 PlaybackSeq, uint32 PlaybackFlags, ASkeletalMeshActor& Actor, FAcActorMirrorState& State);
	bool ApplyAuthoritativeRuntimeRig(uint32 SetupId, uint32 AnimState, uint32 PlaybackAnimId,
		float PlaybackFrame, float PlaybackFramerate, uint32 PlaybackSeq, uint32 PlaybackFlags,
		ASkeletalMeshActor& Actor, FAcActorMirrorState& State);
	bool HoldRuntimeRig(uint32 SetupId, ASkeletalMeshActor& Actor, FAcActorMirrorState& State);
	/**
	 * #7283 (server_path): while the presented creature plays an action on the move, pose its legs from the locomotion
	 * the native worker keeps running underneath, fading in and out. True when the pose changed. FramesPerSecond is the
	 * runtime clips' bake rate.
	 */
	bool ApplyLowerBody(uint32 SetupId, const USkeletalMesh& Mesh, USkeletalMeshComponent& Component,
		FAcActorMirrorState& State, float FramesPerSecond);
	/** Drop each Setup's split into legs and upper body: another content slot's joint tables may split it elsewhere. */
	static void ForgetLowerBodySplits();
	bool ApplyReviewClip(uint32 SetupId, FAcReviewClip& Review, ASkeletalMeshActor& Actor, FAcActorMirrorState& State);
	void ClearRuntimeAuthoritativePlayback(ASkeletalMeshActor& Actor, FAcActorMirrorState& State);
	void PublishLegacySnowBoneContactFrame(
		const FAcFrameContextV2& Ctx, const FAcCoherentPresentationFrameV1& Presentation);
	void RebuildEffectBinding(
		const FAcAnimatedObjectPresentationFrameV1& Published,
		uint64 HostGeneration,
		AActor& Actor);
	/** Tear down an actor's part composition. bDestroyFollowers destroys the AcPart* follower components;
	 *  pass false for a runtime-rig locomotion/authoritative MESH SWAP (same setup, same swaps) so the
	 *  followers survive the swap -- ApplyRuntimeRigComposition rebinds them to the new mesh's bones and
	 *  reconciles the set, avoiding a destroy/recreate gap in which the base bones are hidden (retained
	 *  across a same-bone-count SetSkeletalMesh) but no follower yet covers them -> the body vanishes for a
	 *  frame or two mid-transition. */
	void ResetPartComposition(AActor* Actor, bool bDestroyFollowers = true);
	void ResetCharacterCustomization(AActor* Actor, FAcActorMirrorState& State);
	void ApplyNoDrawVisibility(AActor* Actor, UMeshComponent* Leader,
		bool bNoDraw, FAcActorMirrorState& State);
	/** Track the mirrored static objects the weather pass wraps, with their material identity (#2785). */
	void TrackStaticSurfaceWeather(const FAcCoherentPresentationFrameV1& Presentation);
	/** Wrap one mirrored actor's lit mesh slots in its landblock's coverage. */
	void WrapMirroredSurfaceWeather(UAcWorldStreamer& Streamer, AActor& Actor, uint32 ObjectId, uint32 Word,
		uint32 MaterialType, uint32 MaterialFlags);
	/** Writes the actor's response, snow history/mode and coverage-height gate on its own weather
	 *  materials. True when a shared cached one was left unwritten: the actor's wrap must run again
	 *  to give it a copy of its own (#7384, #8432). */
	bool ApplyDynamicSurfaceWeatherState(AActor& Actor, int32 OutdoorSnowMode,
		bool bActorSheltered = false, float SnowHistory = 0.0f,
		bool bLandblockHasCoverageHeight = true, bool* bOutWroteAny = nullptr);
	/**
	 * A2b-2b: apply live composition (palette shifts, texture overrides, part swaps) onto the RUNTIME
	 * skeletal rig via per-instance component material overrides. Resolves the resident rig's per-slot compose metadata (owning part,
	 * AC surface, base texture/palette, palette index map) and recomposes matching sections. Rebuilds
	 * from scratch each call (cheap: cached MIDs/textures + SetMaterial); the caller gates it on the
	 * composition signature. Returns true when the rig's compose metadata was resolved (so the caller
	 * can retry while the mesh build is still pending).
	 */
	bool ApplyRuntimeRigComposition(AActor* Actor, uint32 SetupId, uint32 MotionKey,
		const TArray<int32>* SwapIdx, const TArray<int32>* OverrideIdx,
		const TArray<int32>* ShiftIdx, const struct AcBridgeFrame* Frame,
		const TArray<uint32>& PalHashes, TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges = {});
	/** #3192: the base rig's live paint per material slot: the texture each draws (an override's target
	 *  when retextured) and its composed palette, copied out of Frame. Null without a resident rig. */
	TSharedPtr<const struct FAcRuntimeSlotPalettes> CaptureRuntimeSlotPalettes(uint32 SetupId, uint32 MotionKey,
		const FAcCharacterTextureRemaps& Remaps, const TArray<int32>* ShiftIdx, const struct AcBridgeFrame& Frame) const;
	/** Visit the palette-indexed slots of a captured paint, each with the index map each recolour samples. */
	void ForEachPaintedSlot(const struct FAcRuntimeSlotPalettes& Paint, FPaintedSlotVisitor Visitor);
	/** #3192: the rig's palette-indexed texels by palette index, each slot in its captured paint. */
	TOptional<TMap<uint16,FLinearColor>> ComputeRuntimePaletteTexels(const struct FAcRuntimeSlotPalettes& Paint);
	/** Refreshes per-instance composition when its inputs change. Part swaps and texture overrides still
	 *  apply during palette overflow. Native publishes shifts as a unit per object, so complete rows can
	 *  supply a color measurement even when another object's palette did not fit. False when the portal
	 *  tunnel's allowance for this frame is spent and the refresh waits for a later one (#9240). */
	bool MaintainRuntimeRigComposition(struct FAcActorMirrorState& State, AActor* Actor, uint32 SetupId,
		const TArray<int32>* SwapIdx, const TArray<int32>* OverrideIdx,
		const TArray<int32>* ShiftIdx, const struct AcBridgeFrame* Frame,
		const TArray<uint32>& PalHashes, bool bNoDraw, TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges,
		bool bNativeSource);
	/** A2b-2b: build (or fetch, cached by texture+palette hash) the per-instance MID that renders one
	 *  palette-indexed section recolored to a live composed palette -- a transient RGBA texture
	 *  (composedPalette[index]) bound to the section's own runtime master. The recolor samples the given
	 *  index Map; TextureKeyId (the sampled texture's id -- the slot's own, or an override target) keys the
	 *  shared cache so two dyes of one slot, or an override vs the original, never reuse one MID. Null if
	 *  the recolor build fails. Shared by base rig sections and part-swap followers. */
	class UMaterialInstanceDynamic* ResolveRuntimeRecolorMID(
		const struct FAcRuntimeSkeletalMaterialSlot& Slot,
		const struct FAcRuntimePaletteIndexMap& Map, uint32 TextureKeyId,
		const struct AcPalette& Pal, uint32 PalHash, class UMeshComponent& Wearer);
	/** A2b-2b dyed clothing: resolve the recolor MID for one palette-shifted slot, honoring texture-map
	 *  overrides. If the slot's current texture is overridden (old_tex -> new_tex), recolor the OVERRIDE
	 *  texture's palette index map (read from the mounted corpus) so a dyed re-textured piece samples the
	 *  correct palette range; otherwise
	 *  recolor the slot's own baked index map. The texture's authoring palette family is never compared
	 *  to the composed palette's base: the client applies one composed palette per part to every
	 *  palette-indexed surface on it, and a base-palette replacement (the bronze creature variants)
	 *  never matches the authoring family. Null to skip (unpaletted, or no override map available),
	 *  leaving whatever a prior pass installed on the slot. */
	class UMaterialInstanceDynamic* ResolveRuntimeShiftMID(
		const struct FAcRuntimeSkeletalMaterialSlot& Slot,
		const TArray<struct FAcRuntimePaletteIndexMap>& OwnIndexMaps,
		uint32 RemappedTexture,
		const struct AcPalette& Pal, uint32 PalHash, class UMeshComponent& Wearer);
	/** A2b-2b: apply this object's live texture-map overrides (old_tex -> new_tex) to one mesh component's
	 *  sections. Shared by the base rig (the skeletal component) AND every part-swap follower (a static
	 *  mesh component): a fully/partly part-swapped character carries its clothing/face re-textures as
	 *  overrides targeting the SWAPPED GfxObj surfaces, so the base rig sections (bone-hidden under a swap)
	 *  are not enough -- the follower sections must be re-textured too or a clothed NPC keeps its followers'
	 *  DEFAULT baked textures (wrong dye + a default face). Slots parallel the component's material slots. */
	bool ApplyRuntimeTextureOverrides(
		class UMeshComponent* MeshComp,
		const TArray<struct FAcRuntimeSkeletalMaterialSlot>& Slots,
		const FAcCharacterTextureRemaps& Remaps, int32 FollowerPart = INDEX_NONE);
	/** What an incomplete runtime composition waits on (#4502): the content-cache keys it queued, and
	 *  whether anything else (a refused request, a compose not yet resident) needs the revision retry. */
	struct FRuntimeComposeAwait
	{
		TArray<uint64> Content;
		bool bRevision = false;
		/** Waits on work off the game thread that moves no revision: retry next tick. */
		bool bPoll = false;
	};
	/** Set by MaintainRuntimeRigComposition around one composition; null otherwise (nothing records). */
	FRuntimeComposeAwait* ActiveComposeAwait = nullptr;
	/** Request a content source a composition needs and say whether the composition must stay
	 *  incomplete for it; records the wait in ActiveComposeAwait when one is set. */
	bool IsRuntimeContentPending(uint32 SourceId, bool bTextureOnly);
	/** Loot-material recolor for static item actors (a dropped or wielded sword, a shield): the same
	 *  texture-override and palette-shift recolor the rig applies, on the item's bound Setup mesh. A
	 *  merged Setup mesh has no part-to-slot map, so palette shifts apply only when every shift on the
	 *  object names the same composed palette (an item's parts share one in practice). A Remastered
	 *  replacement (AcItemReplacement) takes that palette as a tint over its authored base colour. */
	void ApplyStaticItemRecolors(const struct AcBridgeFrame& Frame,
		const struct FAcCoherentPresentationFrameV1& Presentation, bool bCustomizationChannelsComplete);
	/** #8701: that recolor on a preview's static item (an item in a pack, from its native appearance), with its
	 *  Remastered overlay attached first so the recolor reaches it. Every entry of Frame is the item's. False while its
	 *  textures or recolour are still preparing, so the caller asks again. */
	bool ApplyStaticPreviewRecolor(class UStaticMeshComponent& Component, uint32 SetupId, const struct AcBridgeFrame& Frame,
		const TArray<int32>& OverrideIdx, const TArray<int32>& ShiftIdx, const TArray<uint32>& PalHashes, uint32 WeenieClassId,
		TOptional<uint32> HeldPlacementId);
	struct FStaticItemRecolorState
	{
		TWeakObjectPtr<class UStaticMeshComponent> Component;
		/** The Remastered replacement's recolored materials (one per LOD), held strongly only by the overlay
		 *  showing them. */
		TArray<TWeakObjectPtr<class UMaterialInterface>> ItemMaterials;
		/** The payload the overrides draw (AcItemReplacement::FindMaterialPayload); empty draws Classic. */
		FString Payload;
		uint32 SetupId = 0;
		uint32 Signature = 0;
		uint64 ResidentRevision = 0;
		bool bIncomplete = false;
		/** Set when ItemMaterials were made: if no overlay held them and one was collected, rebuild them. */
		bool bItemMaterial = false;
		/** The Remastered recolour was still being prepared off the game thread (#4408): rebuild next tick. */
		bool bRecolorPending = false;
	};
	TMap<uint32, FStaticItemRecolorState> StaticItemRecolors;
	/** Where the next item recolor pass starts: the first item the last pass deferred, so a slice that keeps
	 *  rebuilding one item early in the list cannot starve the rest (#4502). */
	int32 StaticItemRecolorScanStart = 0;
	/** Surface-weather bookkeeping for a mirrored static object (#2785). Skeletal mirrors keep the same
	 *  fields in PresentationStates. */
	struct FStaticSurfaceWeatherState
	{
		uint32 ItemMaterialType = 0;
		uint32 ItemMaterialFlags = 0;
		/** Unset when the item's material identity or a recolor replaced its materials. */
		TOptional<uint32> AppliedBlock;
		uint32 AppliedComponents = 0;
		bool bInInteriorCell = false;
		bool bHasCoverageHeight = true;
	};
	TMap<uint32, FStaticSurfaceWeatherState> StaticSurfaceWeatherStates;

	/** A2b-2b: per-instance runtime-rig composition MIDs and recolored/override textures, shared across actors by
	 *  content key (a re-dyed palette or an override texture builds once). The rig's shared cache MIDs must never be
	 *  mutated, so composition installs these via SetMaterial. Composition re-applies on every motion change (the sig
	 *  folds the motion key), so an uncached MID there floods the UObject pool. Made on first use. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcRecolorMaterialCache> RecolorMaterials = nullptr;
	class UAcRecolorMaterialCache& GetRecolorMaterials();
	/** Restored outfits of Restored part pieces (issue #2722), created on first use. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcRestoredOutfits> RestoredOutfits = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView;
	/** Read for the loading hold's budget scale (#4480). It ticks later: last frame's hold. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcTeleportGate> TeleportGate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UAcEffectsDomain> Effects = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem;

	/** ADR 0033 P3 runtime-skeletal route. The cache owns the built USkeletalMesh/USkeleton/
	 *  UAnimSequence, keyed by (Setup, Motion) -- so the domain holds no per-mesh state: the applied
	 *  mesh component roots what the cache built, and the cache LRU-manages its own memory. Zero-cook
	 *  world-art A2a broadened this from one hardcoded Setup to the whole rig corpus. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeSkeletalCacheDomain> RuntimeSkeletalCache;
	/** A2b-2b: the static bound-mesh cache (mounts runtime-bound-mesh-corpus.accontent), used to
	 *  resolve a part-swap's target GfxObj (0x01) into a follower UStaticMesh at runtime. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeContentCache;
	TSharedPtr<IMattekarRenditionParticipant> SkeletalRenditionParticipant;
	// Representative-route provenance for the configured archive. With an accepted Local set that
	// lists the skeletal archive, PackContentId is the Local content id and Sha256 is the recorded
	// artifact hash (installed-set provenance, Milestone C); otherwise both are the archive's own
	// hash (self-contained, the command-line gate). The full artifact struct is assembled in the
	// .cpp (which includes the planning header).
	TArray<uint8> RuntimeSkeletalArchivePackContentId;
	TArray<uint8> RuntimeSkeletalArchiveSha256;
	FString RuntimeSkeletalArchiveRelativePath;
	uint64 RuntimeSkeletalArchiveBytes = 0;
	// Per-(Setup, Motion) runtime->cooked route retreat: a single motion whose runtime rig failed to
	// build (budget / construction) stops re-attempting THAT motion until the archive is reconfigured --
	// keyed by (SetupId<<32 | MotionKey), NOT by Setup, so one unbuildable motion (e.g. a malformed
	// action clip) does not poison the Setup's other motions (its idle/walk/run keep resolving). A whole
	// Setup being unavailable would strand a live character on its last motion (the "stuck idle after
	// casting" a per-Setup memo caused when an action motion failed to assemble).
	struct FRuntimeSkeletalFailedRoute
	{
		FString RouteId;
		EMattekarRepresentationFallbackReason Reason{};
	};
	TMap<uint64, FRuntimeSkeletalFailedRoute> FailedRuntimeSkeletalRoutes;
	// The component roots its render objects; this pin keeps those objects inside cache accounting
	// until it stops referencing them. Separate from applied-state tags, which can reset during a hold.
	struct FRuntimeSkeletalBinding
	{
		uint32 SetupId = 0;
		uint32 MotionKey = 0;
		bool bMirroredActor = true;
		uint32 ObjectId = 0;
		TWeakObjectPtr<USkeletalMesh> Mesh;
		TWeakObjectPtr<UAcRuntimeAnimSequence> Sequence;
	};
	TMap<TWeakObjectPtr<USkeletalMeshComponent>, FRuntimeSkeletalBinding> RuntimeSkeletalBindings;
	/** The bindings of mirrored actors among the thousands of scenery. A key whose binding is gone drops out in passing. */
	TSet<TWeakObjectPtr<USkeletalMeshComponent>> MirroredSkeletalBindings;
	bool ReleaseStaleBinding(const TWeakObjectPtr<USkeletalMeshComponent>& Key, const FRuntimeSkeletalBinding& Binding);
	/** The mirrored actors' share of ReconcileRuntimeSkeletalBindings, for every frame. */
	void ReconcileMirroredSkeletalBindings();
	// Setups whose runtime (cookless) rig is in the corpus but whose Base-manifest representation POLICY
	// plans the COOKED rig (PolicyCookedOnly) -- e.g. the cookless character rig is not yet enabled by the
	// policy, the expected editor / not-yet-fully-cookless state. Populated by ResolveRuntimeSkeletalMesh
	// and read by HasRuntimeRig, which then reports false so the presentation loop takes the cooked path
	// once instead of re-planning + retreating the runtime route every frame (issue #848). ONLY the
	// policy reason latches: it is base-owned and bound at discovery, hence stable for the configure epoch
	// on which this memo is reset. Capability/renderer-derived cooked reasons are deliberately NOT latched
	// -- they can flip within a session (a live renderer change republishes the capability snapshot / plan
	// generation, ADR 0033) and must re-resolve so the route activates once it becomes eligible (the
	// full-cookless rollout). Cleared on a corpus/policy reconfigure (ConfigureRuntimeSkeletalArchive /
	// ResetRuntimeSkeletalRoutes), which re-arms the plan check.
	TSet<uint32> RuntimeRigPolicyIneligibleSetups;
	/** Per-tick [char-prof] counters: authoritative rigs whose held cursor skipped the re-pose, and
	 *  those positioned this tick (issue #1268). Reset at the top of TickDomain. */
	int32 ProfileAuthoritativeHeld = 0;
	int32 ProfileAuthoritativePositioned = 0;
	/** Authoritative rigs whose cursor moved but which kept their last pose this tick, not due by IsPoseDue (#4702). */
	int32 ProfileAuthoritativeDeferred = 0;
	/** The rendition status inputs the representation planner reads (ApplyRepresentationPlan:
	 *  policy, renderer capability, runtime-cache participant) plus the catalog/commit generations.
	 *  Sampled once per tick; a change bumps RuntimePlanEpoch so the per-rig steady-state
	 *  shortcuts -- which otherwise never re-plan -- take one full resolve each (issue #1268). */
	struct FRuntimePlanInputsV1
	{
		int64 CatalogEpoch = 0;
		int64 CommittedGeneration = 0;
		int64 RendererRequiredCapabilityMask = 0;
		int32 RendererFeatureLevel = 0;
		int32 RuntimeContentCacheParticipantCount = 0;
		int32 RepresentationPolicyScopeCount = 0;
		int32 RepresentationPolicyExactCount = 0;
		bool bRendererCapabilityPublished = false;
		bool bRepresentationPolicyLoaded = false;
		bool operator==(const FRuntimePlanInputsV1& Other) const
		{
			return CatalogEpoch == Other.CatalogEpoch &&
				CommittedGeneration == Other.CommittedGeneration &&
				RendererRequiredCapabilityMask == Other.RendererRequiredCapabilityMask &&
				RendererFeatureLevel == Other.RendererFeatureLevel &&
				RuntimeContentCacheParticipantCount == Other.RuntimeContentCacheParticipantCount &&
				RepresentationPolicyScopeCount == Other.RepresentationPolicyScopeCount &&
				RepresentationPolicyExactCount == Other.RepresentationPolicyExactCount &&
				bRendererCapabilityPublished == Other.bRendererCapabilityPublished &&
				bRepresentationPolicyLoaded == Other.bRepresentationPolicyLoaded;
		}
	};
	FRuntimePlanInputsV1 LastRuntimePlanInputs;
	uint64 RuntimePlanEpoch = 1;
	/** Sample the plan inputs and bump RuntimePlanEpoch when they moved. Called once per tick;
	 *  the corpus reconfigure and the rendition commit bump the epoch directly. */
	void RefreshRuntimePlanEpoch();
	/** The frame's customization side tables indexed by object, plus one hash per published
	 *  palette (issue #1268). Rebuilt only when the bridge frame moves (a UE tick often re-sees the
	 *  retained frame), and a palette slot whose bytes repeat keeps its hash instead of re-hashing
	 *  8 KB per slot per tick. */
	struct FFrameCustomizationIndexV1
	{
		TMap<uint32, TArray<int32>> OverridesByObject;
		/** Each object's texture overrides (old -> new) from the last frame whose overrides were complete: which
		 *  remastered worn piece a part takes (ADR 0056). */
		TMap<uint32, TMap<uint32, uint32>> RetargetByObject;
		/** Whether this bridge epoch has had a complete override frame: until it has, no object's texture set is
		 *  known and no piece is chosen. */
		bool bRetargetKnown = false;
		TMap<uint32, TArray<int32>> PartSwapsByObject;
		TMap<uint32, TArray<int32>> PalShiftsByObject;
		TArray<uint32> PalHashes;
		/** Per palette shift of the frame, in its order: the part and the palette it draws with. */
		TArray<TPair<int32, int32>> ShiftPalettes;
		/** The frame left out palettes that did not fit: an object without one may only have lost it. */
		bool bPalettesTruncated = false;
		/** Each object's swapped GfxObj per part (0 = the Setup's own part) and the Setup they were
		 *  published for, from the last frame whose part swaps were complete: a truncated frame must
		 *  not strip a Restored outfit, and a later Setup change must not inherit them. */
		struct FPartGfxV1
		{
			uint32 SetupId = 0;
			TArray<uint32> Parts;
		};
		TMap<uint32, FPartGfxV1> PartGfxByObject;
	};
	struct FRetainedPaletteV1
	{
		uint32 BaseDid = 0;
		uint32 ColorCount = 0;
		uint32 Hash = 0;
		/** The native palette it was read from (FAcNativePaletteStamps); 0 when the client numbers none. */
		uint64 Stamp = 0;
		/** Replaced, never changed, when the slot's content moves, so a character can keep the ones it wore. */
		TSharedPtr<const TArray<uint32>> Colors;
	};
	FFrameCustomizationIndexV1 CustomizationIndex;
	/** Remastered worn recolours (ADR 0056; AcCharacterPresentationRestoredOutfit.cpp): each piece's and garment's
	 *  part palette over its authored colours. False while a piece's recolour is still being prepared (it polls). */
	bool ApplyWornRecolors(USkeletalMeshComponent& Component, const struct FAcRestoredOutfitCompose& Outfit,
		const TArray<int32>& ShiftIdx, const FAcCharacterTextureRemaps& Remaps, const struct AcBridgeFrame& Frame,
		const TArray<uint32>& PalHashes);
	UMaterialInstanceDynamic* FindWornGarmentMaterial(const struct FAcRestoredWornRecolor& Recolor,
		TConstArrayView<uint32> LiveColors, uint32 PaletteHash);
	/** A garment's recoloured material per (regions, palette hash); the drawing components hold them. The entry
	 *  keeps the regions weakly, so an address reused after its outfit is pruned never finds another's material.
	 *  The regions' texture is shared by every palette's material (it is found on any live entry of its regions). */
	struct FWornGarmentMaterial
	{
		TWeakPtr<const void> Region;
		TWeakObjectPtr<UMaterialInstanceDynamic> Material;
		TWeakObjectPtr<UTexture2D> RegionsTexture;
		float IndexScale = 255.0f;
	};
	TMap<TPair<const void*, uint32>, FWornGarmentMaterial> WornGarmentMaterials;
	/** A garment tinted through its payload's palette.json (ADR 0056): its region tints measured over the covered retail
	 *  surfaces in the live palettes (each shifted part's, else its default), on a material cached per (authored
	 *  material, its reaches and tints). The entry keeps the authored material weakly, so an address reused after a
	 *  reload never finds another garment's material. */
	UMaterialInstanceDynamic* FindWornTintMaterial(const struct FAcRestoredWornRecolor& Recolor,
		const TMap<int32, int32>& PaletteByPart, const struct AcBridgeFrame& Frame);
	struct FWornTintMaterial
	{
		TWeakObjectPtr<UMaterialInterface> Source;
		TWeakObjectPtr<UMaterialInstanceDynamic> Material;
	};
	TMap<TPair<const void*, uint32>, FWornTintMaterial> WornTintMaterials;
	TArray<FRetainedPaletteV1> RetainedPalettes;
	uint32 CustomizationIndexBridgeEpoch = 0;
	uint64 CustomizationIndexFrameIndex = 0;
	bool bCustomizationIndexValid = false;
	/** The rows CustomizationIndex was last built from. A new frame usually repeats them, and then only its palettes are
	 *  read again. Revision counts the builds that followed a change. */
	struct FCustomizationRowsV1
	{
		TArray<AcTextureOverride> Overrides;
		TArray<AcPartSwap> PartSwaps;
		TArray<AcPalShift> PalShifts;
		uint32 Truncated = 0;
		/** Every object with its Setup: a swap is indexed under the Setup its object has. */
		uint32 SetupHash = 0;
		uint32 Revision = 0;
	};
	FCustomizationRowsV1 CustomizationRows;
	/** Takes the frame's rows; false when they are the ones already held. */
	bool TakeCustomizationRows(const struct AcBridgeFrame& Frame);
	/** Stamps, when known, describe Frame's palette slots. */
	void RefreshPaletteHashes(const struct AcBridgeFrame& Frame, const struct FAcNativePaletteStamps* Stamps);
	void RefreshFrameCustomizationIndex(const struct AcBridgeFrame& Frame, uint32 BridgeEpoch,
		const struct FAcNativePaletteStamps* Stamps = nullptr);
	void ApplyCommittedCharacterRigSteady(const struct AcObject& Object, ASkeletalMeshActor& Actor,
		struct FAcActorMirrorState& State, TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges);
	FAcActorMirrorState& UpdateRuntimeAnimationCursor(const FAcFrameContextV2& Ctx,
		const FAcAnimatedObjectPresentationFrameV1& Published, bool bDyingCreature = false);
	void PoseDyingCreature(const FAcFrameContextV2& Ctx, const FAcAnimatedObjectPresentationFrameV1& Published,
		ASkeletalMeshActor& Actor);
	int32 ProfileComposeApplies = 0;
	int32 ProfileComposeIncomplete = 0;
	int32 ProfileRecolorBuilds = 0;
	int32 ProfileRecolorDeferred = 0;
	// The representative Setup + normalized idle motion key. RuntimeSkeletalSetupId is retained for the
	// proof harness + pre-world preview (which target 0x02000001); the live route resolves any Setup in
	// the corpus. Every corpus rig with a motion table bakes its idle under RuntimeSkeletalMotionKey (must match datpipe
	// RuntimeSkeletalCorpusIdleKey). It is a RESERVED synthetic (stance 0xFFFF never real) key so the
	// idle-alias fallback can never collide with a real cycle -- the prior 0x003D0005 WAS NonCombat-Walk,
	// so a fallback to the alias played walk instead of idle.
	uint32 RuntimeSkeletalSetupId = 0x02000001;
	uint32 RuntimeSkeletalMotionKey = 0xFFFF0003;
	// The key whose descriptor carries a live mirrored rig until retail's cursor arrives: the normalized
	// idle, or the default animation for a Setup with no idle (IsRuntimeDefaultOnlySetup, #3380).
	uint32 RuntimeCarrierKey(uint32 SetupId) const;
	bool bRuntimeSkeletalReady = false;
	// True when the route provenance was bound to an accepted Local set (Milestone C), false for
	// the self-contained command-line gate. Harness-observable so the installed-set proof can
	// assert the route is genuinely installed-set-provenanced.
	bool bRuntimeSkeletalProvenanceLocalSet = false;

	TMap<uint32, FAcActorMirrorState> PresentationStates;
	/** The next FAcActorMirrorState::RuntimeColorRevision: unique across states, so a respawned object never repeats one. */
	uint32 NextRuntimeColorRevision = 1;
	/** Which life of each object, and which of its actor's, the last frame presented. */
	struct FActiveObjectV1
	{
		uint64 ObjectEpoch = 0;
		uint64 HostGeneration = 0;
	};
	TMap<uint32, FActiveObjectV1> ActiveObjects;
	TMap<uint32, FCharacterEffectBindingV1> EffectBindings;
	FPresentationSourceEpochV1 EffectBindingSourceEpoch;
	FLegacySnowBoneContactFrameV1 LegacySnowBoneContactFrame;
	uint64 NextLegacySnowPoseGeneration = 1;
	uint64 PresentationGeneration = 1;
	bool bDynamicSurfaceWeatherEnabled = true;

};
