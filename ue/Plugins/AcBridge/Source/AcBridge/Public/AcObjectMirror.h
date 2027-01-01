#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcPresentationFrame.h"
#include "AcTransformSampleBuffer.h"
#include "AcRemoteErrorSmoother.h"
#include "AcServerPathFollower.h"
#include "AcRemoteRunningJump.h"
#include "AcLandingEase.h"
#include "AcStickyEase.h"
#include "AcAnimationCursorSampler.h"
#include "AcRetainedPartSampler.h"
#include "AcRestingFootprint.h"
#include "AcCorpseBoneMeasure.h"
#include "AcCorpseFootprint.h"
THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END
#include "AcObjectMirror.generated.h"

class AActor;
class UAcBridgeSubsystem;
class UAcAssetLibrary;
class UAcWorldStreamer;
class UStaticMesh;
class USkeletalMesh;
class UMeshComponent;
class ULightComponent;
class ASkeletalMeshActor;

enum class EAcActorRetireOwnerV1 : uint8
{
	CharacterPresentation = 1u << 0,
	Effects = 1u << 1,
};

/** The Restored outfit a character was last found in, with everything that chose it: while none of it changes, the answer
 *  stands (UAcCharacterPresentationDomain::PresentedRuntimeMesh). */
struct FAcPresentedOutfit
{
	TWeakObjectPtr<USkeletalMesh> Outfit;
	TWeakObjectPtr<USkeletalMesh> RigidMesh;
	uint64 PlanEpoch = 0;
	uint32 SetupId = 0;
	uint32 MotionKey = 0;
	/** The frame's part swaps and texture overrides, for all objects. */
	uint32 CustomizationRevision = 0;
	uint32 TextureSignature = 0;
	/** Its palettes' colours: robes that share meshes and textures differ by them alone. */
	uint32 PaletteSignature = 0;
	uint32 Reloads = 0;
	uint8 CharactersRequest = 0;

	bool operator==(const FAcPresentedOutfit&) const = default;
};

/**
 * Presentation state owned by one mirrored object and erased on despawn.
 * Effect emitters retain their separate per-emitter lifecycle.
 */
struct FAcActorMirrorState
{
	TWeakObjectPtr<class UAcFixtureSmokeComponent> FixtureSmoke;
	/** Candidate identity of the rendition-aware Setup mesh currently assigned to a
	 *  static actor. The generation triggers resolution; this identity suppresses a
	 *  redundant presentation apply when the resolved candidate is unchanged. */
	FString AppliedStaticMeshCandidateIdentity;
	/** Asset-library generation that produced the currently assigned static mesh. */
	uint64 AppliedStaticMeshGeneration = 0;
	/** Last eligible fixture mesh checked for authored art. Only undo a receiver we assigned. */
	TWeakObjectPtr<UStaticMesh> AmbientCandidate;
	bool bAssignedPropChannels = false;
	/** The wield placement variant the currently assigned static mesh was resolved for (issue #1515):
	 *  0 = canonical, else WieldPlacementVariant's placement_id + 1. A change (equip/drop/pickup re-poses the item)
	 *  re-resolves the mesh even when the shared cache generation has not moved. */
	uint32 AppliedStaticMeshPlacementVariant = 0;
	TArray<uint32> StaticPartSwaps;
	/** The swapped mesh's ObjDesc look (#8396): SurfaceTexture changes and the composed palette, kept across a
	 *  truncated channel like the swaps themselves. */
	TMap<uint32, uint32> StaticPartSwapTextureRemap;
	TArray<uint32> StaticPartSwapPalette;
	TWeakObjectPtr<UStaticMesh> SwappedStaticMesh;
	uint32 StaticPartSwapSetupId = 0;
	uint32 StaticPartSwapPlacementId = 0;
	uint64 StaticPartSwapDatGeneration = 0;
	bool bHasSwappedStaticGeometry = false;
	/** Anchor-first mirroring (ADR 0014 P2b amendment): the actor was spawned as an ANCHOR before its
	 *  static mesh was resident, so per-object presentation (audio emitters, particles, decals) can
	 *  attach from the object's first frame. The mesh component is empty (invisible) until the async
	 *  load lands; the reconcile assigns it then and clears this. The object is held OUT of visual
	 *  realization (LandblocksWithPendingObjects -> the portal gate) while this is set. */
	bool bStaticMeshPending = false;
	/** Spawned static although its Setup has a rig, because the item had no playback yet (WantsRuntimeRig, #8556):
	 *  the mirror respawns it on the rig if valid playback appears later. */
	bool bRigAwaitsPlayback = false;
	/** The Setup the object was last seen recoloured on (a palette or texture change), 0 for none: a
	 *  recoloured object keeps no placed prop (#4292; LatchRecolor in AcObjectMirrorInternal.h). */
	uint32 RecoloredSetupId = 0;
	FName ChestFinish = NAME_None;
	uint32 PaletteTintSetupId = 0;
	float PaletteCosDelta = 0.0f;
	float PaletteSinFactor = 0.0f;
	/** Anchor-first mirroring, skeletal path (ADR 0014 P2a amendment): the skeletal actor was spawned as
	 *  an ANCHOR before its runtime rig/idle mesh was resident, so per-object presentation (audio
	 *  emitters, particles, decals sourced from a creature) can attach from the object's first frame --
	 *  the same starvation #1472 fixed for the static path. The actor is spawned HIDDEN with no bound mesh
	 *  (no ref/T-pose flash); the reconcile binds the mesh and reveals it once the rig resolves, then
	 *  clears this. The object is held OUT of visual realization (LandblocksWithPendingObjects -> the
	 *  portal gate) while this is set, so "spawned" no longer implies "resident" for this path either. */
	bool bSkeletalMeshPending = false;
	/** Diagnostic identity of the applied runtime rig. Empty means no rig is applied. */
	FString AppliedCharacterMeshPath;
	/** Typed mirror of the runtime sentinel in AppliedCharacterMeshPath: the (Setup, key) the
	 *  runtime rig presents -- the initial carrier key, or the raw animId when authoritative --
	 *  and 0 for nothing applied. Set only through the helpers below so the
	 *  per-frame checks compare integers instead of formatting and parsing the string. */
	uint32 AppliedRuntimeSetupId = 0;
	uint32 AppliedRuntimeKey = 0;
	bool bAppliedRuntimeAuthoritative = false;
	bool IsRuntimeRigApplied() const { return AppliedRuntimeKey != 0; }
	void SetAppliedRuntimeRig(uint32 SetupId, uint32 Key, bool bAuthoritative)
	{
		AppliedCharacterMeshPath = bAuthoritative
			? FString::Printf(TEXT("runtime-auth:0x%08X:0x%08X"), SetupId, Key)
			: FString::Printf(TEXT("runtime-skeletal:0x%08X:0x%08X"), SetupId, Key);
		AppliedRuntimeSetupId = SetupId;
		AppliedRuntimeKey = Key;
		bAppliedRuntimeAuthoritative = bAuthoritative;
	}
	void ResetAppliedMesh()
	{
		AppliedCharacterMeshPath.Reset();
		AppliedRuntimeSetupId = 0;
		AppliedRuntimeKey = 0;
		bAppliedRuntimeAuthoritative = false;
	}

	/** This actor has a runtime rig available for composition and source-driven posing. */
	bool bRuntimeSkeletalRig = false;

	/** Timestamped authoritative character poses. Players/creatures render a short time behind the
	 *  newest sample so high-speed run/jump motion remains smooth at AC's 20-30 Hz sim cadence. */
	FAcTransformSampleBufferV1 CharacterMotion;

	/** Last target used by the legacy low-latency smoother for non-character movers. */
	TOptional<FVector> InterpLastTargetLoc;
	/** The visual offset of a resting object from its client place: a rig on Remastered furniture, a loose item on
	 *  whatever lies under it (#10202: AcGroundItemSettle). */
	double RestingSupportLiftCm = 0.0;
	double NextRestingSupportCheckSeconds = 0.0;
	/** How far road stones already raise the object (LiftOntoRoadPaving). */
	double RoadPavingLiftCm = 0.0;
	/** Where a corpse's bones lie, kept while it lies still (#10483). */
	FAcCorpseBoneMeasure CorpseBones;
	/** What a loose item's last measurement was made for: it is measured again only when one of these changes. */
	struct FGroundItemMeasure
	{
		uint32 SetupId = 0;
		FTransform PlaceAbsolute = FTransform::Identity;
		FBox Drawn{ForceInit};
		uint32 SurfaceRevision = 0;
		bool bFalling = false;
		/** Its surroundings may still be streaming in until then. */
		double UnsettledUntilSeconds = 0.0;
		double NextSeconds = 0.0;
	};
	TOptional<FGroundItemMeasure> GroundItem;

	/** Whether the actor is currently hidden because the client stopped drawing the object
	 *  (AC_OBJ_NODRAW: a collided projectile before its server delete). Tracked so we toggle
	 *  visibility only on change. Defaults false (a fresh actor is visible). */
	bool bHidden = false;

	/** The mesh components the NODRAW path ITSELF hid (only those that were visible when it
	 *  ran) -- so un-hiding restores exactly these and never re-shows a mesh another path
	 *  deliberately hid. Weak: components die with the actor. Empty unless bHidden. */
	TArray<TWeakObjectPtr<UMeshComponent>> NoDrawHidden;

	/** The object has been drawn (AC_OBJ_NODRAW clear) at least once: a default-only animated fixture blocks the
	 *  camera only then (UAcObjectMirror::AnimatedFixtureBlocksCamera). */
	bool bEverDrawn = false;
	/** The object has been a missile (AC_OBJ_IS_MISSILE): it is never a fixture for the camera, though a landed spell
	 *  projectile reads SOLID again for a while (UAcObjectMirror::AnimatedFixtureBlocksCamera). */
	bool bEverMissile = false;
	/** An animated fixture's camera proxies are blocking (AcAnimatedFixtureCamera, #2807): the object
	 *  is SOLID and drawn. Tracked so the proxies toggle only on change. */
	bool bCameraProxyBlocking = false;
	/** The rig mesh blocking proxies last attached to: a new clip's mesh needs them reattached (#3380). */
	TWeakObjectPtr<const USkeletalMesh> CameraProxyRigMesh;
	/** Presentation-only header insert on a double door in a fitted oculus-to-hall opening. */
	TWeakObjectPtr<UStaticMeshComponent> RecessedHeader;
	/** Presentation-only stone closing a closed secret door's opening on each fitted side (AcDrudgeSecretDoor). */
	TWeakObjectPtr<UStaticMeshComponent> SecretDoorFacing;
	TWeakObjectPtr<UStaticMeshComponent> SecretDoorOtherFacing;
	/** With both sides closed, the door's own drawing handed over (AcDrudgeSecretDoor) and its flags to restore. */
	uint8 SecretDoorSource = 0;
	TWeakObjectPtr<class UAcHoltburgPresentationComponent> AcidPool;
	TWeakObjectPtr<UStaticMeshComponent> Tulip;
	uint8 TulipVariant = 0;
	TWeakObjectPtr<const USkeletalMesh> HeaderRigMesh;
	uint8 HiddenHeaderSections = 0;


	/** Whether this actor is currently using AC_OBJ_STATIC_PLACEMENT semantics. Only
	 *  static-mesh actors qualify; skeletal actors remain Movable for animation. */
	bool bStaticPlacement = false;

	/** A2b-2b: signature of the composition we last applied to the RUNTIME skeletal rig via
	 *  per-instance component material overrides -- folds the applied runtime motion key together with
	 *  the part-swap / texture-override / palette-shift set signatures. The motion key is included
	 *  because SetSkeletalMesh (a locomotion mesh swap) clears the component's override materials, so
	 *  the composition must re-apply on a mesh swap as well as on a live re-dye/re-equip. Unset == must
	 *  (re)apply. */
	TOptional<uint32> AppliedRuntimeComposeSig;
	/** The last runtime composition came back incomplete (a follower mesh or override texture still
	 *  building, or the rig's compose not yet resident). Rather than re-running the full recompose
	 *  every tick until it lands (issue #1269: 34 rigs at 2-5 ms per tick in Arwic), the retry waits
	 *  for what it was waiting on. The content-cache requests it queued are named in
	 *  RuntimeComposeAwaitedContent (cache keys), and it retries once one of them is no longer pending
	 *  (#4502: during an arrival a cache commits something every tick, so waiting for either cache's
	 *  revision to move retried every waiting character every tick). Anything not named there (a
	 *  refused request, a rig compose not yet resident) sets bRuntimeComposeAwaitsRevision and falls
	 *  back to waiting for either cache's resident revision to move past the one recorded here. A wait
	 *  on work running off the game thread (a worn piece's recolour preparation, #4408), which moves
	 *  neither, sets bRuntimeComposePolls and retries every tick until it lands. */
	bool bRuntimeComposeIncomplete = false;
	TArray<uint64> RuntimeComposeAwaitedContent;
	bool bRuntimeComposeAwaitsRevision = false;
	bool bRuntimeComposePolls = false;
	/** When this character began keeping its previous outfit while the one it changed into is built (#9280); 0 when it
	 *  is not. Its composition stays the previous outfit's until then. */
	double OutfitHeldSinceSeconds = 0.0;
	/** When this character, new in view, began waiting unseen for its first outfit to be put together off the game thread
	 *  (#9372); 0 when it is not waiting. BodyPresentedFrame: the frame (GFrameCounter) that first showed it, 0 before; a body
	 *  shown once never waits unseen again. */
	double OutfitAwaitedSinceSeconds = 0.0;
	/** The outfit it was last found in, kept while nothing that chooses it changes. */
	FAcPresentedOutfit PresentedOutfit;
	/** A character not drawn yet has waited for a piece of its outfit to be read (#9434). */
	bool bOutfitAwaitedPieces = false;
	/** How much of that wait went to reads; the outfit's build has the usual wait on top. */
	double OutfitReadSeconds = 0.0;
	uint64 BodyPresentedFrame = 0;
	uint64 RuntimeComposeContentRevision = 0;
	uint64 RuntimeComposeSkeletalRevision = 0;

	/** A2b-2b: the last non-empty runtime palette-shift signature this actor composed with. When a
	 *  crowded frame overflows the 64-palette bridge channel, this actor's palette shifts vanish for
	 *  that frame (part_swaps/overrides survive); reusing this last value in the compose signature
	 *  keeps it stable, so the composition is NOT torn down and rebuilt palette-less -- the recolor
	 *  from the last complete frame persists until a fresh palette frame arrives. 0 == none yet. */
	uint32 LastRuntimePaletteSig = 0;
	/** The palettes its garment-covered parts last drew with, by part (ADR 0056): a frame that leaves palettes out must
	 *  not change which garment it wears. */
	TMap<int32, TSharedPtr<const TArray<uint32>>> WornPalettes;
	/** The composed runtime rig's palette-indexed texels by palette index (#3192): linear colour sum
	 *  (RGB) and texel count (A), each part in its live shift or its surface's default palette; and the
	 *  composition signature it was measured at. Unset without palette-indexed surfaces. */
	TOptional<TMap<uint16,FLinearColor>> RuntimePaletteTexels;
	/** The live paint per material slot those texels were measured from, kept for a replacement's
	 *  markings (#3240). Null without a measure. */
	TSharedPtr<const struct FAcRuntimeSlotPalettes> RuntimeSlotPalettes;
	TOptional<uint32> RuntimeColorSig;
	/** Changes (unique across states) whenever RuntimePaletteTexels is measured again, so a reader of the measure
	 *  recomputes what it derives only when it moved. 0 before the first. */
	uint32 RuntimeColorRevision = 0;
	/** A measure is owed but the last frame's palettes were truncated; take it on a complete frame. */
	bool bRuntimeColorPending = false;

	/** Landblock whose baked coverage wrapper is currently applied to every lit mesh slot. Unset when
	 *  composition, texture overrides, or palette shifts replace materials and require a re-wrap. */
	TOptional<uint32> AppliedSurfaceWeatherBlock;
	/** The actor's mesh components at that wrap. A presentation part added later (a shop sign, an
	 *  authored prop's parts) changes it, so the part is wrapped in the object's coverage too. */
	uint32 AppliedSurfaceWeatherComponents = 0;
	/** v48 material identity. Whole-object metadata applies to ordinary item meshes;
	 * composed follower slots currently use unknown material identity. */
	uint32 ItemMaterialType = 0;
	uint32 ItemMaterialFlags = 0;
	/** Desired P6A dynamic snow state. Re-applied whenever composition creates fresh wrappers. */
	float SurfaceSnowHistory = 0.0f;
	uint8 SurfaceSnowHistoryMode = 1;
	bool bHasSurfaceSnowHistory = false;
	/** Per-actor shelter state and landblock coverage-height flag (#8432). */
	bool bSurfaceSnowSheltered = false;
	bool bSurfaceSnowUseCoverageHeight = true;
	bool bInInteriorCell = false;


	/** Protocol v39 authoritative raw-node state. DID + generation identify the current CSequence
	 *  node; frame is supplied every tick. */
	bool bUsingAuthoritativePlayback = false;
	uint32 AuthoritativePlaybackDid = 0;
	uint32 AuthoritativePlaybackSeq = 0;
	FAcAnimationCursorSampler AnimationCursor;
	FAcAnimationCursorSampler::FSample DisplayAnimationCursor;
	FAcRetainedPartSampler RetainedPartHistory;
	FAcRetainedPartSampler::FSample DisplayRetainedParts;
	FAcRetainedPartSampler::FSample AppliedRetainedParts;
	TWeakObjectPtr<UObject> RetainedPartInstance;
	TOptional<FTransform> RetainedPartComponentTransform;
	FIntVector RetainedPartWorldOrigin = FIntVector::ZeroValue;
	uint32 AnimationCursorSetupId = 0;
	double AnimationDisplayTime = 0.0;
	/** The fractional display frame the runtime authoritative clip was last positioned and posed at
	 *  (issue #1268): while the cursor holds, the pose already on the component is the pose, so
	 *  the per-frame SetPosition + TickAnimation + RefreshBoneTransforms is skipped. Unset until
	 *  the clip is first positioned; reset on every clip swap and on leaving authoritative. */
	TOptional<float> AuthoritativePositionedFrame;
	/** The rig was last posed while the engine drops bone updates (undrawn), so the renderer still has an older pose (#9337). */
	bool bPoseSendDropped = false;
	/** #7283 (b): the pose before the last clip switch (local bone transforms) and when it began fading out. */
	TArray<FTransform> ClipBlendFrom;
	double ClipBlendStartSeconds = 0.0;
	/**
	 * #7283: the legs' locomotion pose under an action on the move (local bone transforms), how far it is faded in, when
	 * it last updated, and whether the anim instance has it.
	 */
	TArray<FTransform> LowerBodyLegs;
	float LowerBodyWeight = 0.0f;
	double LowerBodySeconds = 0.0;
	bool bLowerBodyApplied = false;
	/** UAcCharacterPresentationDomain::RuntimePlanEpoch when this actor's runtime rig last went
	 *  through the full route resolve (issue #1268). The steady-state shortcuts (semantic and
	 *  authoritative) require it to be current, so a plan-input change re-plans every rig once. */
	uint64 AppliedRuntimePlanEpoch = 0;
};

/**
 * The live-object mirror domain (ADR 0010): spawns/moves/despawns one UE actor per live AC
 * object from the bridge's frame object table (keyed by AC object_id, on the game thread each
 * tick), and applies everything that rides those actors -- runtime texture overrides, part-swap
 * armor composition + palette tinting (ADR 0005), setup lights + DAT particle emitters, and the
 * animation state machine (locomotion blends, actions, stance transitions, in-place turn/strafe,
 * anim-frame particle hooks). Registered right after the asset library: the streamer, lighting,
 * overlay, and marker domains all tick after it (markers anchor to its actors). The
 * player-derived context fields the loop used to compute inline (player landblock/cell/pose,
 * SeenLandblocks) are computed by the subsystem's pre-scan and consumed through FAcFrameContextV2.
 */
UCLASS()
class ACBRIDGE_API UAcObjectMirror : public UAcDomain
{
	GENERATED_BODY()

public:
	static double GetCharacterInterpolationDelaySeconds();
	/** How far behind its sim clock the native local player is drawn: 0 (faithful) unless the switch is Modern. */
	static double GetLocalPlayerSmoothingDelaySeconds(const UWorld* World);
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	//~ Read-only introspection for the AcBridgeEditor MCP toolset (answers "what did
	//~ the mirror actually spawn?" -- which ac-bridge/shared-memory can't see) and the
	//~ marker mirror's anchor resolution.
	/** Currently mirrored actors, keyed by AC object_id. */
	const TMap<uint32, TWeakObjectPtr<AActor>>& GetMirroredActors() const { return Actors; }
	/** Presentation-only XY offset used by the rendered-character pick. */
	FVector GetRemoteSmoothingOffset(uint32 ObjectId) const
	{
		if (const FVector* PathOffset = ServerPathOffsets.Find(ObjectId))
		{
			return *PathOffset;
		}
		const FAcRemoteErrorSmoother* Smoother = RemoteSmoothers.Find(ObjectId);
		const FAcRemoteRunningJump* Jump = RemoteRunningJumps.Find(ObjectId);
		return (Smoother ? Smoother->GetOffset() : FVector::ZeroVector) +
			(Jump ? Jump->GetOffset() : FVector::ZeroVector);
	}
	TOptional<FAcAnimationCursorSampler::FSample> GetRemoteLandingRunPose(uint32 ObjectId) const;
	/** True while the object stands in a room that does not exist for the player (#9343): not drawn, picked or on the compass. */
	bool IsInUnseenRoom(uint32 ObjectId) const { return ObjectsInUnseenRooms.Contains(ObjectId); }
	/** Show an actor another domain hid. In an unseen room it stays hidden, until the room exists. */
	void ShowMirroredActor(uint32 ObjectId);
	/** Whether this corpse stays hidden because the creature it replaces is still drawn dying. */
	bool IsCorpseHeldForDeath(const FAcCoherentPresentationFrameV1& Presentation, uint32 CorpseId) const;
	/** The mirrored actor for an AC object_id, or null. */
	AActor* FindMirroredActor(uint32 ObjectId) const
	{
		const TWeakObjectPtr<AActor>* Found = Actors.Find(ObjectId);
		return Found ? Found->Get() : nullptr;
	}
	bool HasSwappedStaticMesh(uint32 ObjectId) const;
	AActor* FindDyingCreatureActor(uint32 ObjectId) const
	{
		const TWeakObjectPtr<AActor>* Found = DyingCreatureActors.Find(ObjectId);
		return Found ? Found->Get() : nullptr;
	}
	/**
	 * Carries a point placed from the newest bridge frame (a particle census position on the object) onto where the
	 * object is drawn this frame. A character renders a short time behind its newest pose (CharacterMotion), so an
	 * effect placed at the client's position would lead a moving one. Identity for an object drawn at its newest pose.
	 */
	FTransform GetNewestToDrawn(uint32 ObjectId) const;
	/** Vertical presentation offset to carry into the rig's retained world-space parts. */
	double GetRestingSupportLift(uint32 ObjectId) const;
	/**
	 * The newest client pose of a character drawn behind it (CharacterMotion): the frame a client-placed effect on it
	 * is expressed in before it is carried onto the drawn actor. False for anything drawn at its newest pose (a static
	 * placement, a chased mover, a presentation override).
	 */
	bool TryGetNewestCharacterPose(uint32 ObjectId, FTransform& OutNewest) const;
	/** True for a currently placed creature/player that can receive an inventory give. */
	bool IsInventoryGiveTarget(uint32 ObjectId) const
	{
		return InventoryGiveTargets.Contains(ObjectId);
	}
	/**
	 * #3490: True for a currently placed item (AC_OBJ_IS_ITEM) that is not a missile: what may be picked up off the
	 * ground. The world-name answer still decides the drag (FAcWorldNameEntry: its item type, not stuck); the bridge
	 * sets the flag by that rule and also refuses a corpse (BF_CORPSE), stuck or not (ac_solid_fixture.h AcIsItem).
	 */
	bool IsLooseWorldObject(uint32 ObjectId) const
	{
		return LooseWorldObjects.Contains(ObjectId);
	}
	/** Whether an object with these flags lies loose (IsLooseWorldObject): an item (v170, #4883) that is none of the
	 *  kinds that never lie loose. A missile does not: an arrow or a thrown weapon in the air is an item by its
	 *  weenie (v169). */
	static bool IsLooseObjectFlags(uint32 ObjectFlags)
	{
		return (ObjectFlags & AC_OBJ_IS_ITEM) != 0u &&
			(ObjectFlags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE | AC_OBJ_IS_DOOR | AC_OBJ_SOLID |
				AC_OBJ_HOUSE_HOOK | AC_OBJ_IS_MISSILE)) == 0u;
	}
	/** Whether a published object spawns on its Setup's runtime rig rather than as a static mesh. The rig corpus
	 *  takes a Setup when any weenie pairs it with a motion table, so a few ACE quest packs put the plain sack
	 *  (0x02000181) in it, and every sack then drew as a rig: no placed prop, no item payload (#8556). An item the
	 *  client gives no animation (no valid playback: no motion table) and whose Setup has no default loop never
	 *  moves, so it takes the static path like any other item. Creatures, doors, chests and corpses are not items, and
	 *  a missile keeps its rig. Native can publish an object a frame before its first cursor, so an item sent static
	 *  here respawns on its rig once valid playback appears (FAcActorMirrorState::bRigAwaitsPlayback). */
	static bool WantsRuntimeRig(const AcObject& Object, bool bSetupHasRig, bool bSetupHasDefaultAnimation)
	{
		if (!bSetupHasRig)
		{
			return false;
		}
		const bool bItem = (Object.flags & AC_OBJ_IS_ITEM) != 0u &&
			(Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE | AC_OBJ_IS_MISSILE)) == 0u;
		return !bItem || bSetupHasDefaultAnimation || (Object.playback_flags & AC_PLAYBACK_VALID) != 0u;
	}
	/** Whether an animated fixture's camera proxies block (AcAnimatedFixtureCamera, #2807): a door while SOLID and
	 *  drawn, or a default-only fixture (no motion table, bDefaultOnlySetup) while SOLID once it has been drawn
	 *  (bEverDrawn), keeping its collision through NODRAW as its static body did (#3380), and never once it has been
	 *  a missile (bEverMissile). A spell's projectile has no motion table either: a Frost Bolt reads SOLID and
	 *  undrawn before the client first sets its missile bit and again at its target's head when it lands, each for
	 *  well over a quarter second, and its camera proxies pushed the follow camera off it at every cast. */
	static bool AnimatedFixtureBlocksCamera(uint32 ObjectFlags, bool bDefaultOnlySetup, bool bEverDrawn,
		bool bEverMissile)
	{
		if ((ObjectFlags & AC_OBJ_SOLID) == 0u || bEverMissile)
		{
			return false;
		}
		const bool bDoor = (ObjectFlags & AC_OBJ_IS_DOOR) != 0u && (ObjectFlags & AC_OBJ_NODRAW) == 0u;
		return bDoor || (bDefaultOnlySetup && bEverDrawn);
	}
	uint64 GetActorHostGeneration(uint32 ObjectId) const
	{
		const uint64* Generation = ActorHostGenerations.Find(ObjectId);
		return Generation ? *Generation : 0;
	}
	void AcknowledgeActorRetire(uint32 ObjectId, EAcActorRetireOwnerV1 Owner);
	void AcknowledgeAllActorRetires(EAcActorRetireOwnerV1 Owner);
	void FinalizeActorRetires(uint64 SourceFrameIndex, bool bForce);
	/** Flush any unseen mirrored actors whose retirement was deferred behind portal cover (#9947). */
	void FlushDeferredDespawns();
	void BeginCharacterPresentationReadinessFrame();
	void MarkCharacterPresentationPending(uint32 LandblockWord);
	/** The placeholder cube mesh -- an actor whose static mesh != this is a real imported mesh. */
	UStaticMesh* GetCubeMesh() const { return CubeMesh; }
	/** This frame's footprints of objects resting outdoors, for ground cover to bend around (#2827). */
	const TArray<FAcRestingFootprintV1>& GetRestingFootprints() const { return RestingFootprints; }

	//~ Const count accessors for the subsystem's periodic status log, stall warning, and the dev
	//~ screenshot one-shot (P5 precedent: the log's output format stays byte-identical; the counts
	//~ just read through these now).
	int32 GetMirroredActorCount() const { return Actors.Num(); }
	/** Classify the mirrored actors for the status log: real static meshes, skeletal actors, and
	 *  placeholder cubes. The remainder (total - all three) is empty static actors: pending anchors and
	 *  Setups that are empty by design (issue #1532), neither of which draws a cube. */
	void CountMirroredActorKinds(
		int32& OutRealMeshes, int32& OutSkeletalActors, int32& OutPlaceholderCubes) const;
	/** Renderer-facing root mobility of live mirrored actors. */
	void CountMirroredActorMobility(int32& OutStaticActors, int32& OutMovableActors) const;
	/** Number of authoritative static placements that unexpectedly changed transform this session. */
	uint64 GetStaticPlacementTransformCorrectionCount() const
	{
		return StaticPlacementTransformCorrections;
	}
	/** Portal-space readiness (ADR 0014 P2c/P2a): true when every published in-world object in the given
	 *  landblock (cell_id >> 16) is REALIZED. With anchor-first mirroring (P2a/P2b amendments) an object's
	 *  mirrored actor now exists before its mesh is resident, so realization is tracked SEPARATELY from
	 *  the anchor: an object holds this landblock while its static mesh is still loading
	 *  (bStaticMeshPending) or its skeletal rig/idle mesh is still loading and the actor stays hidden
	 *  (bSkeletalMeshPending) -- i.e. until the mesh binds and (for skeletal) the actor is revealed posed.
	 *  Later per-instance presentation loads are gated separately via
	 *  LandblocksWithPendingCharacterPresentation. The teleport gate ANDs this with the streamer's
	 *  IsLandblockRealized so the portal does not drop until the destination's NPCs are ready to show,
	 *  not just its terrain/scenery -- otherwise a new NPC whose setup is still streaming would flash a
	 *  ref/T-pose on reveal. An ABSENT-asset object realizes as a visible static placeholder (a skeletal
	 *  anchor whose rig resolves absent is retired and respawned as one), so a missing asset never hangs
	 *  the gate; only a still-LOADING (or budget-deferred) object holds it, and both resolve within the
	 *  hold (the ADR 0012 15 s fail-safe backstops any pathology). */
	bool AreObjectsInLandblockRealized(uint32 LandblockWord) const
	{
		return !LandblocksWithPendingObjects.Contains(LandblockWord) &&
			!LandblocksWithPendingCharacterPresentation.Contains(LandblockWord);
	}

	/** Spawn one transient DAT-backed actor for the pre-world creation preview. HeldPlacementId is how a hand holds it, 0
	 *  for an item with no pose of its own for that hand; unset, it rests. */
	AActor* SpawnPreWorldPreviewActor(
		uint32 SetupId, const FTransform& InitialTransform, TOptional<uint32> HeldPlacementId = {});

	//~ Presentation transform overrides (issue #1504). A creature replacement that fits its own
	//~ hands re-seats the client's wielded child objects on those hands. The override replaces
	//~ ONLY the rendered world transform of the mirrored actor; the client keeps identity,
	//~ equipped slot, equip/unequip and lifetime, and the mirror keeps spawning/retiring the
	//~ actor. The mirror applies the override on its own tick so its chaser and static-placement
	//~ paths never fight the owner, and drops it when the object retires or the bridge is lost.
	//~ The owner clears it when it stops driving the object; the client transform then snaps back.
	void SetPresentationTransformOverride(uint32 ObjectId, const FTransform& WorldTransform)
	{
		PresentationTransformOverrides.Add(ObjectId, WorldTransform);
	}
	void ClearPresentationTransformOverride(uint32 ObjectId)
	{
		PresentationTransformOverrides.Remove(ObjectId);
	}
	bool HasPresentationTransformOverride(uint32 ObjectId) const
	{
		return PresentationTransformOverrides.Contains(ObjectId);
	}
	/** Apply a client-authored creation composition through the normal DAT path. */

	// The runtime mesh variant an object's live placement_id selects (issue #1515): the wield/hold/worn
	// placement id for an equipped item, the hook placement for an item on a house hook (#3969), or unset
	// (canonical) for ground/at-rest and other objects. bHeld is IsHeld(object_id): Default (0) selects
	// its variant only for a held object, since unheld world scenery also reads 0. Shared by the spawn
	// path, the per-tick reconcile and the item recolor so all request the same variant; public so the
	// refresh-policy automation test can pin the mapping.
	static TOptional<uint32> WieldPlacementVariant(uint32 PlacementId, bool bHeld);
	/** A placement an item takes on a house hook: Other (102), Hook (103), and the unnamed 99 and 104-108. */
	static bool IsHookPlacement(uint32 PlacementId) { return PlacementId == 99 || (PlacementId >= 102 && PlacementId <= 108); }
	/** A static-placement object settles once and stays Static. A held item never does, even when the
	 *  client flags it static: it rides its holder's animated hand, so as a static placement it went
	 *  Movable, was re-placed and went Static again every frame (#3816). */
	static bool WantsStaticPlacement(uint32 ObjectFlags, bool bHeld)
	{
		return (ObjectFlags & AC_OBJ_STATIC_PLACEMENT) != 0 && !bHeld;
	}
	/** True when this tick's attachment records parent the object to another (a wielded or held item).
	 *  Rebuilt at the top of each coherent TickDomain, so domains ticking after the mirror read this
	 *  frame's answer. */
	bool IsHeld(uint32 ObjectId) const { return HeldObjectParents.Contains(ObjectId); }
	/** The object this tick's attachment records parent ObjectId to (its wielder), or 0 when it is not held. */
	uint32 GetHolder(uint32 ObjectId) const
	{
		const uint32* Parent = HeldObjectParents.Find(ObjectId);
		return Parent ? *Parent : 0;
	}
	/** Everything this tick's attachment records parent to HolderId (its weapon, shield and ammunition). */
	void GetHeldObjects(uint32 HolderId, TArray<uint32>& OutObjectIds) const;

private:
	friend class FAcObjectMirrorHeldObjectsTest;
	friend class FAcObjectsInUnseenRoomsTest;
	// Rebuild HeldObjectParents from this frame's v95 attachment records (children are held).
	void RebuildHeldObjects(const FAcFrameContextV2& Ctx);
	friend class FAcCharacterAttachmentTest;
	friend class FAcMirroredStaticWeatherTest;
	friend class FAcActorSnowShelterTest;
	friend class FAcTranslucentActorWeatherTest;
	friend class FAcFreeCameraPictureTest;
	friend class FAcWorldTeardownSkipsRedundantDestroyTest;
	void BeginActorRetire(uint32 ObjectId, uint64 SourceFrameIndex);
	// bOutMeshPending (anchor-first, ADR 0014 P2a/P2b amendments): set true when the actor was spawned as
	// an anchor but its mesh is still async-loading (empty/invisible static component, or a hidden bound-
	// less skeletal actor); the caller then holds the object out of visual realization until the reconcile
	// assigns/binds the mesh. Null-safe.
	// bAllowPendingAnchor: true (default, the per-tick mirror) permits the anchor-first spawn above. false
	// (the pre-world preview, which has NO per-tick reconcile to finish a pending anchor) suppresses it --
	// a still-loading mesh returns null with bOutMeshPending set instead of allocating an actor the caller
	// would just destroy and re-spawn every frame, restoring the no-allocation gate-on-resident retry.
	// bPreviewHeld: a preview's figure holds it, which no attachment record says (IsHeld).
	AActor* SpawnPlaceholder(uint32 ObjectId, uint32 SetupId, uint32 PlacementId,
		const FTransform& InitialTransform, bool bStaticPlacement, bool* bOutMeshPending = nullptr,
		bool bAllowPendingAnchor = true, bool bPreviewHeld = false);
	AActor* SpawnSkeletal(uint32 ObjectId, uint32 SetupId, uint32 PlacementId,
		const FTransform& InitialTransform, bool bStaticPlacement, bool* bOutMeshPending = nullptr,
		bool bAllowPendingAnchor = true, bool bPreviewHeld = false);
	// Reconcile a mirrored static actor's mesh each tick: assign it when its async load lands
	// (anchor-first, ADR 0014 P2b amendment), re-resolve on a Setup-cache generation change, and record
	// the applied identity. Returns true while the actor is an anchor whose mesh is not yet resident, so
	// the caller holds the object out of visual realization (the portal gate). False for a non-static
	// actor or once the mesh is assigned.
	bool ReconcileMirroredStaticMesh(AActor* Actor, uint32 SetupId, uint32 PlacementId, bool bHeld,
		FAcActorMirrorState& State, bool bJustSpawned, bool bStaticPlacement);
	// The mesh a static actor shows when its Setup resolved to nothing (not pending): null for a Setup
	// the corpus marks empty by design (issue #1532 -- the actor stays as an invisible anchor for
	// audio/particles/decals), else the visible placeholder cube for genuinely missing or failed art.
	UStaticMesh* UnresolvedStaticMesh(uint32 SetupId, TOptional<uint32> PlacementVariant) const;
	// Reconcile a mirrored skeletal ANCHOR each tick (anchor-first, ADR 0014 P2a amendment): while its
	// runtime rig/idle mesh is still async-loading the actor exists (hidden, no mesh) so audio/particles
	// can attach, but is held out of visual realization. Once the mesh resolves, bind + reveal it and
	// clear the hold. Returns true while the anchor's mesh is not yet resident (caller holds the portal);
	// false for a non-skeletal actor or once the mesh is bound and revealed. Null-safe on the component.
	// bOutStranded (null-safe): set true when a pending rig resolved to a genuine absence -- the caller
	// must retire the hidden anchor so it respawns via the visible static placeholder fallback (retiring
	// here would invalidate the State reference the caller holds); the return stays true (portal held)
	// until that replacement spawns.
	/** The presentation a skeletal fixture (doors, portals, the life stone) carries once its rig is bound. */
	static void AttachSkeletalPresentation(AActor& Actor, uint32 SetupId);
	bool ReconcileMirroredSkeletalMesh(AActor* Actor, uint32 SetupId, uint32 ObjectId,
		FAcActorMirrorState& State, bool* bOutStranded = nullptr);
	// Per-tick transform steps split out of TickDomain. The override (issue #1504) wins when an
	// owner has substituted this object's rendered transform; otherwise a static placement is
	// left at its authoritative transform and settled back to Static after any correction.
	bool ApplyPresentationTransformOverride(AActor& Actor, uint32 ObjectId, FAcActorMirrorState& State,
		bool bStaticPlacement);
	void SettleStaticPlacement(AActor& Actor, uint32 ObjectId, FAcActorMirrorState& State,
		const FTransform& TargetTransform, const FVector& Location);
	// TickDomain's per-object pass, split into phases called only from TickDomain (in this order, once
	// per published object). FObjectTickPass (defined in AcObjectMirrorInternal.h) carries the tick's
	// loop-invariant tuning and references to the accumulators TickDomain publishes after the loop.
	// The bool phases return false where the object loop used to continue to the next object.
	struct FObjectTickPass;
	bool ApplySwappedStaticMesh(AActor& Actor, const AcObject& Obj, FAcActorMirrorState& State,
		const FObjectTickPass& Pass, bool bStaticPlacement);
	void TickMirroredObject(const FAcAnimatedObjectPresentationFrameV1& PresentedObject, FObjectTickPass& Pass);
	/** A new object's anchor spawn: false when the frame budget defers it or the spawn fails. */
	bool SpawnMirroredActor(const AcObject& Obj, uint64 PublishedObjectEpoch, const FTransform& TargetTransform,
		bool bWantsStaticPlacement, FObjectTickPass& Pass, AActor*& OutActor, bool& bOutSpawnedMeshPending);
	/** Pending-mesh flags, material identity, static-placement class and the mesh reconciles: false
	 *  when a stranded skeletal anchor was retired (the actor and State are then gone). */
	bool ReconcileMirroredActorState(const AcObject& Obj, AActor* Actor, FAcActorMirrorState& State,
		bool bJustSpawned, bool bSpawnedMeshPending, bool bWantsStaticPlacement, FObjectTickPass& Pass,
		bool& bOutStaticPlacement);
	void MoveMirroredActor(AActor* Actor, const AcObject& Obj, FAcActorMirrorState& State,
		const FTransform& TargetTransform, const FVector& Location, const FQuat& Rotation, float ObjScale,
		bool bStaticPlacement, bool bCharacterMover, bool bJustSpawned, FObjectTickPass& Pass);
	void UpdateRestingSupport(AActor& Actor, const AcObject& Object, const FVector& NativeLocation,
		FAcActorMirrorState& State, bool bTargetChanged) const;
	/** Draw a loose item on the surface under it (#10202). After its drawing is settled for the frame, so that it is never
	 *  seen going down. */
	void SettleGroundItem(AActor& Actor, const AcObject& Object, const FTransform& TargetTransform,
		FAcActorMirrorState& State, bool bStaticPlacement);
	void ReconcileMirroredFixture(AActor* Actor, const AcObject& Obj, FAcActorMirrorState& State,
		FObjectTickPass& Pass);
	void ReconcileAnimatedFixtureCamera(AActor& Actor, const AcObject& Obj, FAcActorMirrorState& State,
		FObjectTickPass& Pass);
	friend class FAcTeleportHoldStartPredicateTest;
	void DespawnUnseenMirroredActors(const TSet<uint32>& Seen, UAcWorldStreamer* WeatherStreamer,
		uint64 SourceFrameIndex, bool bCovered = false, bool bStartingCoveringHold = false,
		double HoldBudgetScale = 1.0);
	void UpdateDyingCreatureActors(const FAcCoherentPresentationFrameV1& Presentation,
		UAcWorldStreamer* WeatherStreamer);
	void RestoreCorpseVisibility();
	/** Retail has no room, so draws no object, where no building shows one from outside (#9343); the object stays known. */
	void HideObjectsInUnseenRooms(const FAcCoherentPresentationFrameV1& Presentation, const UAcWorldStreamer* Streamer);

	/** Owner subsystem, cached at Initialize (ADR 0010): world access for the spawn paths. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	/** The asset-resolution domain, cached at Initialize (registered first -> non-null here). */
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets;

	/** Read for the loading hold's budget scale (#4480). It ticks after the mirror: last frame's hold. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcTeleportGate> TeleportGate = nullptr;

	/** AC object_id -> mirrored actor. */
	TMap<uint32, TWeakObjectPtr<AActor>> Actors;
	TMap<uint32, TWeakObjectPtr<AActor>> DyingCreatureActors;
	TArray<TWeakObjectPtr<AActor>> CorpsesHiddenForDeath;
	/** The actors HideObjectsInUnseenRooms keeps hidden; a retiring one leaves the set and stays hidden. */
	TSet<TWeakObjectPtr<AActor>> ActorsHiddenInUnseenRooms;
	/** AC object_ids standing in such a room, mirrored yet or not. */
	TSet<uint32> ObjectsInUnseenRooms;
	/** Current coherent frame's placed creatures/players, used by viewport inventory drops. */
	TSet<uint32> InventoryGiveTargets;
	/** Current coherent frame's placed loose objects (IsLooseWorldObject), used by world drags into the Inventory. */
	TSet<uint32> LooseWorldObjects;
	/** Monotonic render-host identity; object ids can be reused within one bridge lifetime. */
	TMap<uint32, uint64> ActorHostGenerations;
	TMap<uint32, uint64> ActorObjectEpochs;
	uint64 NextActorHostGeneration = 1;
	struct FRetiringActorV1
	{
		uint32 ObjectId = 0;
		uint64 HostGeneration = 0;
		uint64 RetireSourceFrameIndex = 0;
		uint8 RequiredAcknowledgementMask = 0;
		uint8 AcknowledgementMask = 0;
		TWeakObjectPtr<AActor> Actor;
	};
	TMap<uint64, FRetiringActorV1> RetiringActors;
	/** Unseen mirrored object ids whose BeginActorRetire was deferred behind portal cover (#9947). */
	TArray<uint32> DeferredDespawnObjectIds;
	uint64 DeferredDespawnSourceFrameIndex = 0;

	/** AC object_id -> all its per-object bookkeeping (applied signatures + anim state), one
	 *  entry per mirrored object so despawn cleanup is a single erase (ADR 0010 P6; was 14
	 *  parallel maps/sets with a hand-maintained shared lifecycle -- see FAcActorMirrorState). */
	TMap<uint32, FAcActorMirrorState> MirrorState;
	/** A world/teleport epoch change is an explicit presentation discontinuity: flush character history. */
	FPresentationSourceEpochV1 MotionSourceEpoch;
	/** AC object_id -> substituted rendered world transform (see SetPresentationTransformOverride). */
	TMap<uint32, FTransform> PresentationTransformOverrides;
	/** AC object_id -> modern smoothing of where a remote character is drawn (#7283). Keyed by object, not actor,
	 *  so a respawned actor for the same object carries on; flushed with the motion source and on despawn. */
	TMap<uint32, FAcRemoteErrorSmoother> RemoteSmoothers;
	/** AC object_id -> the server positions a remote creature is drawn along (#7283 option A), and the drawn offset
	 *  from its simulation while it is; filled while gameplay.modern.server_path is Modern. */
	TMap<uint32, FAcServerPathFollower> ServerPathFollowers;
	TMap<uint32, FVector> ServerPathOffsets;
	/** The world origin the followers' positions are in: a rebase flushes them. */
	FIntVector ServerPathWorldOrigin{FIntVector::ZeroValue};
	void UpdateServerPathFollowers(UWorld* World, bool bEnabled, const FAcServerPathTuning& Tuning);
	void ForgetRemoteDrawing(uint32 ObjectId)
	{
		RemoteSmoothers.Remove(ObjectId);
		ServerPathFollowers.Remove(ObjectId);
		ServerPathOffsets.Remove(ObjectId);
		RemoteRunningJumps.Remove(ObjectId);
	}
	TMap<uint32, FAcRemoteRunningJump> RemoteRunningJumps;
	/** Modern easing of the native local player's landings (#7283), on top of Smooth Own Movement's path. */
	FAcLandingEase LocalPlayerLandingEase;
	/** Modern easing of the native local player's sticky melee turn and hop (#7283), on the same path. */
	FAcStickyEase LocalPlayerStickyEase;
	uint64 StaticPlacementTransformCorrections = 0;
	/** Rebuilt each coherent frame from the mirrored objects; empty out of world. */
	TArray<FAcRestingFootprintV1> RestingFootprints;
	/** Each resting corpse's held grass box (#7893). */
	FAcCorpseFootprintHoldsV1 CorpseFootprintHolds;
	/** Object ids published as an attachment child (held by a creature) this tick, to their parent; see IsHeld. */
	TMap<uint32, uint32> HeldObjectParents;

	/** Landblock words (cell_id >> 16) that still have at least one published in-world object NOT yet
	 *  spawned this tick -- deferred because its mesh/anims are still loading, or the per-tick spawn
	 *  budget was spent. Recomputed each TickDomain and read by AreObjectsInLandblockRealized so the
	 *  teleport gate can hold portal-space until the destination's objects are all on screen. Empty on
	 *  a fully-realized frame (and cleared on bridge loss). */
	TSet<uint32> LandblocksWithPendingObjects;
	TSet<uint32> LandblocksWithPendingCharacterPresentation;

	/** Placeholder mesh (engine cube), kept referenced so it isn't GC'd. */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> CubeMesh;

};
