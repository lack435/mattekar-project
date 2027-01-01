#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcCoveredWorldRendering.h"
#include "AcTeleportGate.generated.h"

class UAcBridgeSubsystem;
class UAcFarTerrainDomain;
class UAcWorldStreamer;
class UAcObjectMirror;
class UAcAssetLibrary;
class UAcBiomeDressingDomain;
class UAcCharacterPresentationDomain;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class UPostProcessComponent;
class UMaterialInstanceDynamic;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UGameViewportClient;
class AAcPortalRig;
class FAcCharacterSceneGrounds;
class FAcHoldAssetPacer;
struct FAcCachedTickTeleport;
struct AcBridgeFrame;
class SWidget;
struct FSlateBrush;
struct FAcTeleportState;
struct FAcPreWorldSnapshotState;

/**
 * Portal-space load-handshake domain (ADR 0012 P1). While the bridge withholds the client's
 * load-complete ack after a teleport (AcTeleport.AC_TP_ACTIVE), this domain holds a plain
 * black camera fade so the player never sees the destination pop in, and it tells the bridge
 * when to release the ack: once UAcWorldStreamer reports the full destination-centered window realized,
 * it publishes readiness (UAcBridgeSubsystem::PublishStreamReady -> AcInput.ue_ready_*). It
 * reveals the world when the bridge clears AC_TP_ACTIVE (the server's teleport lock lifts),
 * with a UE-side max-hold backstop so a stall can never leave the screen black.
 *
 * P2 (2026-07-12) replaces the plain black fade with the reproduced portal-space visual. Following
 * retail (a fullscreen CreatureMode viewport composited over the black-cleared buffer --
 * re/chorizite/portal-space-render.md), the wormhole is rendered by a SceneCapture2D that sees ONLY
 * the tunnel funnel (the RE-dumped mesh, visible-in-scene-capture-only) over black, into a render
 * target; a full-screen HitTestInvisible Slate image draws that RT in the viewport UI pass. Keeping
 * the composite out of the world is essential: an unbound post-process would also run inside the
 * SceneCapture and feed PortalRT back into itself. This is camera-INDEPENDENT: the capture looks down
 * a fixed funnel regardless of the third-person camera. The two captured retail texture layers fill
 * the tunnel's outer/inner mesh subsets, while an instanced purple particle cloud dissolves and
 * reforms a simple player silhouette. Swirl U/V scroll supplies the travel motion while the
 * retail-matched geometry/camera transform stays fixed. Missing assets fall back to the P1 black
 * camera fade. Registered last (ADR 0010) so it can query the world streamer's state.
 */
/** Pure hold-start decision shared between TickDomain and pre-gate Tick 0 cover queries (#9947). */
struct FAcTeleportHoldStartEvaluation
{
	bool bValid = false;
	bool bHaveTeleport = false;
	bool bWorldEntry = false;
	bool bClientWarpStarted = false;
	bool bJump = false;
	bool bNewActive = false;
	bool bWorldExitWarp = false;
	bool bWillBeginHold = false;
	bool bWillBeFastHold = false;
	bool bWillCoverWorld = false;
};

UCLASS()
class ACBRIDGE_API UAcTeleportGate : public UAcDomain
{
	GENERATED_BODY()

public:
	/** True while the transition surface owns presentation for a live load. */
	bool IsHolding() const { return bHolding; }
	/** The transition hides the world completely: a hold that has not begun to open onto it. */
	bool HidesWorld() const { return bHolding && !bRevealing && !bInboundExitPlaying && !bVisualCompleteAwaitingRelease; }
	/** Pure read-only evaluation of whether TickDomain will start a hold (and cover the world) on this tick. */
	FAcTeleportHoldStartEvaluation EvaluateHoldStart(const FAcFrameContextV2& Ctx) const;
	/** True on Tick 0 of a covering transition hold before this domain ticks (ADR 0010 order preserved). */
	bool WillBeginCoveringHoldThisTick(const FAcFrameContextV2& Ctx) const { return EvaluateHoldStart(Ctx).bWillCoverWorld; }
	/** True while the world is already hidden by a hold or about to be covered at the end of this tick. */
	bool IsCoveringOrStartingHold(const FAcFrameContextV2& Ctx) const { return HidesWorld() || WillBeginCoveringHoldThisTick(Ctx); }
	/** Number of completed ticks the current covering hold has hidden the world (0 on Tick 0 or when visible). */
	uint32 GetCoveringHoldTickCount() const { return HidesWorld() ? CoveringHoldTicks : 0u; }
	/** HidesWorld on the way in or between places. A log-off shows the world left while portal space takes it. */
	bool HidesArrival() const { return HidesWorld() && !bWorldExitHold; }
	/** On the way back to the character screens built around the character (#9476), portal space covers everything and the
	 *  log-off cannot be called back: nothing of the world is wanted any more, though the server has yet to confirm. */
	bool HasLeftWorld() const;
	/** The world just left can go a slice at a time: portal space, or the character list that fills the screen, is over it
	 *  until the next character's world begins (#9567). Original View and the retail client take it down at once. */
	bool HidesWorldLeft() const;
	/** On the way in from the ordinary character list, portal space has yet to be drawn: the entering screen stays over
	 *  its first draw, which may be black (#9566). */
	bool AwaitsFirstTunnel() const;
	/** Takes a frame still in the world left (HasLeftWorld) out of it, for every domain. */
	void DropWorldLeft(AcBridgeFrame& Frame);
	/** Seconds the current hold has covered the world (0 when not holding). */
	double GetHoldSeconds(double NowSeconds) const { return bHolding ? NowSeconds - HoldStartSeconds : 0.0; }
#if WITH_DEV_AUTOMATION_TESTS
	bool OwnsRetailPortalSurface(const SWidget& Widget) const;
#endif
	/**
	 * How many reference frames of loading work each frame does while the hold covers the world: the
	 * Frame Rate Limit's scale (AcHoldPacing) while holding, 1 otherwise. Domains that tick before the
	 * gate read last frame's hold, which is one frame late at the hold's edges.
	 */
	double GetHoldBudgetScale() const;
	/** Transition holds begun since the gate started; a script waits for one newer than it saw (ac.Teleport.Status). */
	int32 GetHoldsBegun() const { return HoldsBegun; }
	/**
	 * How much of the HUD, the chat and the plugins' drawing shows, 0 to 1: entering from the screens built around the
	 * character (ac.CharacterScreens) they come in with the world, or at once for a player who is hurt before that, and
	 * they leave as portal space opens on the way back.
	 */
	float GetHudShare() const { return HudShare; }
	/** The same for the plugins' drawing, which can reach the screen before the hold begins. */
	float GetPluginShare() const { return bEntryAhead ? 0.0f : HudShare; }
	/** A character is on their way in from those screens, up to the world's first frame. */
	bool IsEntryAhead() const { return bEntryAhead; }
	/** The logout tunnel is fading out over the character's scene, which the list then shows without its backdrop. */
	bool IsOpeningOntoRoster() const { return RosterFade > 0.0f; }
	/** How much of that scene shows through the tunnel, 0 to 1. */
	float GetRosterShare() const
	{
		return IsOpeningOntoRoster() ? FMath::SmoothStep(0.0f, 1.0f, RosterFade) : 1.0f;
	}
	/** Retained across the world teardown until the logout visual hands off to the roster. */
	bool IsPreWorldPresentationPending() const { return bObservedWorldSession; }
	/** True once the destination satisfies the exact ACK-release readiness predicate. */
	bool IsDestinationReady() const { return bDestinationReady; }
	/** Requests the streamer's portal window for an entry that has no transport hold. */
	bool IsStreamingNativeWorldEntry(uint32 NativeEpoch, uint32 Landblock) const
	{
		return bHolding && bWorldEntryHold && !bSawActive && NativeEpoch != 0 &&
			NativeEpoch == LastNativeWorldEntryEpoch && Landblock == DestLandblock;
	}
	/**
	 * True while the opaque portal tunnel is held on screen and no collapse/reveal has begun -- the phase
	 * during which the portal-space loop should sound. This is a pure VISUAL-hold predicate. Whether the
	 * client has already left portal space (and so stopped dispatching the loop -- the tail to fill) is
	 * read FRESH from the teleport channel by the audio domain, NOT from this gate's mirrored client-mode
	 * state: the audio domain ticks before this gate, so a stale mirror could let a fill overlap the
	 * client's own dispatch on a chained re-entry (issue #1502).
	 */
	bool IsHoldingPortalSpaceVisual() const
	{
		return bHolding && bPortalActive && !bWorldExitHold
			&& !bInboundExitPlaying && !bRevealing && !bVisualCompleteAwaitingRelease;
	}
	/**
	 * True while the logout tunnel is on screen, from the world's collapse until the character list
	 * replaces it (#7338). It outlives the world: the session is gone before the tunnel hands off, so
	 * this is the portal-space loop's signal on the way out, as IsHoldingPortalSpaceVisual is on the way in.
	 */
	bool IsHoldingWorldExitPortalVisual() const
	{
		return bHolding && bPortalActive && bWorldExitHold;
	}
	/**
	 * Make the next teleport's hold a fast one, for a survey tool (the Dungeon Atlas): a black cover with no
	 * portal visual, no minimum hold and no wait for the client's own portal exit, lifted as soon as the player
	 * is at the destination and it has streamed; the bridge also cuts the client's own portal timers (v167
	 * ue_fast_portal). The ack gate is unchanged. StartCellId is the player's full cell before the teleport (0
	 * when unknown): within one landblock, the player leaving it is what says the teleport happened. A hold
	 * that begins more than a few seconds later is an ordinary one; a fast hold whose player does not arrive
	 * within a few seconds becomes one. Called while a fast hold runs (the next stop before this one showed),
	 * it retargets it.
	 */
	void RequestFastHold(uint32 DestinationCellId, uint32 StartCellId);

	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	void OnWorldPresentationHibernated() override;

private:
	bool AreDestinationAssetsReady();
	/**
	 * Asks for every ground around the arrival at once, as soon as the destination is known. A region's own is otherwise
	 * asked for when its page is in, and each takes the graphics driver up to 15 s the first time (#9989).
	 */
	void CompileArrivalGrounds();
	/** While a hold lasts. */
	TSharedPtr<FAcCharacterSceneGrounds> ArrivalGrounds;
	/**
	 * The ground cover alone holds an otherwise ready destination for at most a grace period, so
	 * a tier that never builds cannot keep the player in portal space.
	 */
	bool ResolveBiomeReadiness(bool bBiomeReady, bool bOthersReady, double NowSeconds);
	uint8 LastReadinessMask = MAX_uint8;
	double LastReadinessHoldStart = 0.0;
	double BiomeWaitStartSeconds = 0.0;
	double BiomeWaitHoldStart = 0.0;
	bool bBiomeGraceLogged = false;
	/**
	 * Background PSO precaching holds an otherwise ready destination until it drains, for at most a
	 * grace period, so the first exposed frames do not wait on pipeline creation (#8607).
	 */
	bool ResolvePsoReadiness(uint32 PendingPsoPrecaches, bool bOthersReady, double NowSeconds);
	double PsoWaitStartSeconds = 0.0;
	double PsoWaitHoldStart = 0.0;
	bool bPsoGraceLogged = false;
	/** The way out plays or is over: what streams in now must not keep the player from moving. */
	bool IsWorldShowing() const { return bInboundExitPlaying || bVisualCompleteAwaitingRelease; }
	/** Whether portal space may open onto the ground there is: bHolesCovered as UAcWorldStreamer::AreGroundHolesCovered,
	 *  bFinished when no block wears a stand-in. */
	bool ResolveGroundReadiness(bool bHolesCovered, bool bFinished, double NowSeconds) const;
	/** Remembers when each part of readiness was last open in this hold; ReadyMask has a bit for each. */
	void NoteOpenParts(uint8 ReadyMask, uint32 PendingPipelines, double NowSeconds);
	/** What was noted belongs to another destination. */
	void ForgetOpenParts() { PartsHoldStart = -1.0; }
	/** Which parts are open and when the others closed, for a reveal that did not wait for all; empty if none is open. */
	FString DescribeOpenParts() const;
	double PartLastOpenSeconds[8] = {};
	double PartsHoldStart = 0.0;
	uint32 LastPendingPipelines = 0;
	uint8 OpenParts = 0;
	friend class FAcTeleportGateOpenPartsTest;
	friend class FAcWeatherArrivalTest;
	friend class FAcTeleportGateBiomeGraceTest;
	friend class FAcTeleportGatePsoDrainTest;
	friend class FAcTeleportGateGroundStandInTest;
	friend class FAcPartTextureRemapCompositionTest;
	friend class FAcPortalWorldRenderingTest;
	friend class FAcPortalLogoutLifecycleTest;
	friend class FAcEntryFromCharacterSceneTest;
	friend class FAcNativeLogoutWorldSourceSyncTest;
	friend class FAcPortalRenditionSwitchTest;
	friend class FAcLoginLobbyEntryScenarioTest;
	friend class FAcPortalAuthoredTunnelKeyLightTest;
	friend class FAcWorldHibernationTeleportGateTest;
	friend class FAcWorldStreamerHeldDepartureTest;
	friend class FAcTeleportHoldStartPredicateTest;
	friend class FAcBiomeDressingStaticRuntimeTest;
	FAcTeleportHoldStartEvaluation EvaluateHoldStart(const FAcFrameContextV2& Ctx, bool bHaveT,
		const FAcTeleportState& T, double NowSeconds) const;
	const FAcCachedTickTeleport& GetOrEvaluateTickTeleport(const FAcFrameContextV2& Ctx) const;
	void InvalidateTickTeleportCache() const;
#if WITH_DEV_AUTOMATION_TESTS
	void SeedTickTeleportCacheForTest(const UWorld* World, bool bHaveTeleport,
		const FAcTeleportState& State, double EvalNow, const FAcTeleportHoldStartEvaluation& Eval) const;
#endif
	void TickHibernatedTeleport(const FAcFrameContextV2& Ctx, bool bHaveT, const FAcTeleportState& T);
	void TrackWorldExit(const FAcFrameContextV2& Ctx, const FAcTeleportState& Teleport);
	bool IsNativeReturningToRoster() const;
	/** The native session ended during a log-off, so no character list will come: the lobby is up, and the tunnel goes. */
	bool ReleaseAbandonedWorldExit(const FAcFrameContextV2& Ctx);
	/** Drops the hold at once with everything it put on screen. */
	void AbandonHold();
	bool IsWorldExitSnapshot(const FAcPreWorldSnapshotState& Snapshot);
	void ConfirmWorldExit(double Now);
	// The hand-over between portal space and the character's scene (AcTeleportGateCharacterScene.cpp, #9476).
	/** A hold begins: whether it comes up over the scene's last frame, and whether the HUD waits for the world. */
	void BeginSceneHandOver(bool bWorldEntry, bool bWorldExit);
	/** Portal space's opacity as it comes up over the scene: Classic fades in, Remastered is there at once with its snatch.
	 *  1 once it covers the scene, and for every other hold. */
	float AdvanceEntryFade(float DeltaSeconds);
	/** The Remastered tunnel can be seen: before the engine has its pipelines it is not drawn, and the snatch would be lost. */
	bool IsTunnelDrawn();
	/** Has those pipelines made ahead, while a character is chosen. */
	void ReadyEntryPipelines();
	void TickHudShare(bool bInWorld, float DeltaSeconds);
	/** Once a hold, into the world or within it: a long one says that it still loads, until portal space opens. */
	void SayStillLoading(double NowSeconds);
	/** The way in opens onto the world: past the cut from portal space, or over. */
	bool ShowsArrival(double NowSeconds) const;
	void EndSceneHandOver();
	bool DrawsRemasteredView() const;
	/** The way back leads to the character screens built around the character, and is drawn in the Remastered view. */
	bool LetsWorldGoEarly() const;
	/** The logout tunnel runs on while the character is dressed. */
	bool WaitsForCharacterScene(double NowSeconds) const;
	bool CanOpenOntoRoster() const;
	bool bEntryFades = false;
	float EntryFade = 0.0f;
	/** How far the snatch has drawn the scene in. */
	double EntryPullSeconds = 0.0;
	bool bTunnelStands = false;
	bool bEntryPipelinesAsked = false;
	bool bHudWaits = false;
	bool bHudLeaves = false;
	bool bEntryAhead = false;
	float HudShare = 1.0f;
	/** The player's health when last read while the HUD waits; negative before that. */
	int32 HudWaitHealth = -1;
	bool bSaidStillLoading = false;
	/** That line may still be on the screen. */
	bool bShowsStillLoading = false;
	/** How far the logout tunnel has faded; 0 before it begins to. */
	float RosterFade = 0.0f;
	/** When the server let the character go. */
	double RosterWaitStartSeconds = 0.0;
	bool AdvanceWorldExitVisual(class UWorld* World, double Now);
	/** PendingPsoPrecaches defers a periodic covered render while background PSO compiles run. */
	bool ShouldSuspendCoveredWorld(bool bEligible, double NowSeconds, uint32 PendingPsoPrecaches = 0);
	double LastCoveredWorldRenderSeconds = 0.0;
	void SetCoveredWorldRenderingSuspended(bool bSuspend);
	/** Frame generation is held off while the covered world renders only periodically. */
	void SetFrameGenerationSuspended(bool bSuspend);
	bool bFrameGenerationSuspended = false;
	bool bLastFrameRenderedWorld = true; // the decision for the frame whose time SampleTunnelFrame sees next
	void StartHoldFade(class UWorld* World);
	void RevealFade(class UWorld* World);
	// Dispatch the portal exit interface cue at most once per transition. The cue leads the visible
	// collapse (issue #1496): the fixed cosmetic exit calls this at collapse-start, and the
	// stale-timed, black-fade, and world-entry release paths call it as their reveal begins, so it
	// fires exactly once however the transition resolves.
	void DispatchTeleportExitCueOnce();
	void LogTunnelPerf(double NowSeconds, const TCHAR* Reason);
	void ResetState();

	// --- TickDomain phases, called in this order ---
	/** Filter login's one-frame in-world flaps; bOutWorldEntry is true on a witnessed out-of-world -> in-world frame. */
	void TrackOutOfWorldFrames(const FAcFrameContextV2& Ctx, bool& bOutWorldEntry);
	/** DEV ac.Portal.DebugHold static portal; bOutHandled is true when it owns this tick (TickDomain returns). */
	void TickDebugHold(class UWorld* World, bool& bOutHandled);
	/** Mirror acclient's live exit warp from a successful teleport read; report its rising edge. */
	void MirrorClientWarp(const FAcTeleportState& T, bool& bOutClientWarpStarted);
	/** Track the player landblock; bOutJump is true on a reposition of more than one landblock. */
	void TrackPlayerLandblock(const FAcFrameContextV2& Ctx, bool& bOutJump);
	/** Begin (or re-arm) a transition hold: reset per-transition state and show the portal or black fade. */
	void BeginTransitionHold(class UWorld* World, const FAcFrameContextV2& Ctx, const FAcTeleportState& T,
		bool bJump, bool bNewActive, bool bWorldEntry, bool bWorldExitWarp, bool bClientWarpStarted,
		bool bUseFastHold = false);
	/** Adopt the bridge's published destination while it withholds; a change returns a fixed exit to the tunnel. */
	void RefineDestination(const FAcTeleportState& T, uint32 NativeEntryCellId);
	/** Evaluate the destination-readiness predicate (min-hold floor + assets); bOutAssetsReady is the asset half. */
	void UpdateDestinationReadiness(double Now, bool bNativeArrived, bool& bOutAssetsReady);
	/** Accumulate the variable-duration tunnel frame-time sample. */
	void SampleTunnelFrame(float Dt);
	/** Latch native/fallback exit intent and start the fixed inbound exit. */
	void UpdateExitIntent(const FAcTeleportState& T, double Now, bool bClientWarpStarted,
		bool bClientExitedEdge, bool bAssetsReady);
	/** Publish ue_ready once the bridge is withholding, the destination is ready, and the visual allows control. */
	void PublishDestinationReadyIfAllowed(const FAcTeleportState& Teleport);
	/** Resolve the hold's release edge: restore control, begin the portal reveal, or hand off to the black fade. */
	/** The streamer ticks first, so what it left waiting behind the cover must go before the world shows (#9462). */
	void ClearDeparturesOnceVisible();
	/** Far terrain ticks first too: the seam tiles it left to its budget must be drawn before the world shows (#9512). */
	void FinishGroundOnceVisible(UWorld& World);
	/** Lumen's field of the place was composed under the cover, from meshes still loading their detail (#9658). */
	void RebuildDistanceFieldOnceVisible();
	bool bWorldWasHidden = false;
	void TickHoldRelease(class UWorld* World, const FAcTeleportState& T, bool bClientExitedEdge);

	// --- P2 portal visual (fullscreen SceneCapture + Slate composite) ---
	/** Keep the capture and viewport image mounted for the current Effects rendition.
	 *  Returns false when its assets are unavailable. */
	bool EnsurePortalSpawned(class UWorld* World);
	void ReleasePortalVisual();
	/** Drive travel, dissolve particles, composite opacity, and the exit radial distortion.
	 *  Warp 0 = undistorted; 1 = the extreme ~180-deg-FOV stretch the exit ramps out of. */
	void UpdatePortal(class UWorld* World, float Alpha, float Warp = 0.0f);
	// UpdatePortal stages, called in this order.
	/** Aspect-correct FOV, exposure and the off-axis spin of the capture eye; returns the spin angle (rad). */
	float UpdatePortalCaptureView(USceneCaptureComponent2D* CaptureComp, double Now) const;
	/** Isolated-channel lighting for the tunnel mesh and its key light. */
	void UpdatePortalTunnelLighting(const AAcPortalRig& Rig, UStaticMeshComponent* TunnelComp) const;
	/** Remastered exterior-sky formation parameters on the backdrop material. */
	void UpdatePortalSky(const AAcPortalRig& Rig, double Now, float CaptureSpinRad, const FQuat& BaseQ,
		const FVector& DesiredCenter, float Scale) const;
	/** Classic player-dissolve particle instance transforms. */
	void UpdatePortalDissolveParticles(UInstancedStaticMeshComponent* DissolveComp, float Alpha, double Now) const;
	/** Advance the visual without depending on a successful shared-memory read. Returns true when a
	 *  reveal completed and ended the hold. */
	bool AdvancePortalVisual(class UWorld* World);
	/** Destroy the actor + viewport widget and clear component/MID/RT refs. */
	void DespawnPortal();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer;

	UPROPERTY(Transient)
	TObjectPtr<UAcFarTerrainDomain> FarTerrain = nullptr;

	// The object mirror, cached at Initialize -- consulted alongside Streamer so the portal-space hold
	// waits for the destination's mirrored objects (NPCs: mesh + anims resident) too, not just its
	// terrain/scenery (ADR 0014 P2c). Registered before this domain, so non-null here.
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror;

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets;

	/** Added Meso is allowed to lag only while the Biome domain has hidden it. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBiomeDressingDomain> BiomeDressing;

	/** The destination's Restored Characters outfits (issue #2722) finish rounding before reveal. */
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterPresentationDomain> Characters = nullptr;

	// The spawned transient rig (AAcPortalRig) holding the capture + tunnel + particle components (null
	// when not showing). Parked ~5 km up so the funnel never appears in the player's main view; its
	// co-located SceneCapture renders it via a show-only list into PortalRT, which the gate composites
	// fullscreen. The rig owns the components as a proper archetype; the gate fills the per-transition
	// asset-dependent bits (meshes, materials, RT, dissolve instances, show-only list, warp blendable).
	TWeakObjectPtr<AAcPortalRig> PortalRig;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> PortalRT;
	TWeakObjectPtr<UGameViewportClient> PortalViewport;
	FAcCoveredWorldRendering CoveredWorldRendering;
	/** Gives the engine its loading slice back where a hold can end without another tick. */
	void StopPacingAssets();
	/** Loads the destination's assets while a hold covers the world. */
	TSharedPtr<FAcHoldAssetPacer> AssetPacer;
	/** Tick-scoped teleport snapshot + hold evaluation shared across pre-gate domains and TickDomain (#9947). */
	mutable TSharedPtr<FAcCachedTickTeleport> CachedTickTeleport;
	TSharedPtr<SWidget> PortalWidget;
	TSharedPtr<FSlateBrush> PortalBrush;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> CompositeMID;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> WarpMID;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> DissolveMID;
	TArray<FVector> DissolveBaseLocations;
	TArray<FVector> DissolveScatterOffsets;
	TArray<float> DissolvePhases;
	TArray<float> DissolveScales;

	bool   bPortalActive = false;    // showing the mesh visual (vs the fallback black fade)
	bool   bPortalReplacementPending = false; // the active hold lost its capture during a rendition change
	uint8 MountedPortalRendition = 0; // valid while PortalRig is mounted
	bool   bPortalTunnelAuthored = false; // authored bore imports along -Y; PortalTunnelBaseRotation turns it to capture +X
	bool   bRevealing = false;       // synchronized portal/world FOV warp back to player control
	bool   bDebugWarpActive = false; // DEV: DebugWarp is previewing the exit radial warp statically; gates
	                                 // the WORLD post-process warp on outside a real reveal
	double RevealStartSeconds = 0.0;
	double PortalFirstVisibleSeconds = 0.0; // one-shot entry clock; starts after hidden capture setup

	// acclient's own hidden exit distortion, mirrored from the bridge each tick
	// (AC_TP_CLIENT_WARP / client_warp). For inbound travel its rising edge is an exit-intent signal,
	// not Mattekar's visual schedule: variable load time belongs in the ordinary moving tunnel, then UE
	// plays one fixed cosmetic collapse/reveal after both sides are ready. Logout also owns its
	// visual clock so native teardown cannot truncate the reversed world -> portal animation.
	bool   bClientWarpValid = false;
	float  ClientWarp = 0.0f;
	bool   bClientModeValid = false; // latest non-lapped v53 creature-mode validity
	bool   bClientInPortalSpace = false; // latest valid v53 creature-mode level
	bool   bSawClientWarp = false;   // the native arc was observed; used by logout and stale/fail-safe paths
	bool   bInboundExitRequested = false; // fresh native intent, or the bounded missing-intent fallback
	float  MaxClientWarp = 0.0f;     // per-hold peak, used by the inbound fallback release
	bool   bWorldExitPortalPhase = false; // fixed logout clock has cut from the world to the portal
	bool   bObservedWorldSession = false;
	bool   bWorldExitConfirmed = false;
	uint32 NativeWorldExitEpoch = 0;
	uint32 LastNativeWorldEntryEpoch = 0;
	double WorldExitPortalStartSeconds = 0.0;
	bool   bInboundExitPlaying = false; // fixed-duration portal collapse + world reveal is running
	bool   bVisualCompleteAwaitingRelease = false; // visual ended; logical hold still gates the native ACK
	double InboundExitStartSeconds = 0.0;
	bool   bExitCueDispatched = false; // the exit cue fired for this transition (latched so it leads the collapse once)

	bool   bHolding = false;      // a transition is on-screen (fade held black)
	int32  HoldsBegun = 0;        // BeginTransitionHold calls; never reset, so a teleport's own hold is told apart
	bool   bDropsWorld = false;   // the last frame was taken out of the world left
	bool   bReadySent = false;    // we published ue_ready for this transition's destination
	bool   bDestinationReady = false; // terrain, scenery, actors, and actor appearance are all realized
	double DestinationReadyStartSeconds = 0.0; // begins the bounded missing-intent grace
	bool   bWorldEntryHold = false;   // hold began on a witnessed char-select/loading -> in-world edge
	bool   bWorldExitHold = false;    // hold began on an idle client-warp edge (logout has no teleport msg)
	bool   bSawActive = false;    // the bridge confirmed it is withholding (AC_TP_ACTIVE seen);
	                              // reveal on its falling edge -- covers ready AND fail-safe release
	bool   bSawClientExited = false; // AC_TP_CLIENT_EXITED is a LEVEL held for the rest of the hold. Latch
	                                 // it so only a fresh rising edge can serve as late inbound exit intent.
	bool   bFastHold = false;     // RequestFastHold: black cover, lifted once the player is at FastCell's block
	uint32 FastCell = 0;          // the full cell a fast hold teleports to
	uint32 FastStartCell = 0;     // the player's full cell before it (0 unknown)
	double FastSinceSeconds = 0.0; // when the fast hold began waiting for this target
	bool   bFastRequestPending = false; // a request not yet taken by a hold
	uint32 FastRequestCell = 0;
	uint32 FastRequestStartCell = 0;
	double FastRequestSeconds = 0.0;
	uint32 LastPlayerCell = 0;    // the presentation frame's full player cell, with LastLandblock
	bool   bPlayerCellFresh = false; // this tick's frame read the player's cell (LastPlayerCell is current)
	/** The player stands in the fast target's landblock, and the teleport has visibly moved them there. */
	bool IsFastDestinationConfirmed() const;
	// The fast hold's teleport is still held by the bridge (the cover can lift long before): the client's
	// fixed portal timers are cut (v167 ue_fast_portal) until the bridge releases it.
	bool   bFastTeleportLive = false;
	bool   bFastPortalPublished = false; // the ue_fast_portal level last written
	bool   bFastPortalKnown = false;     // false until written once on this connection (shmem can outlive us)
	/** Hold ue_fast_portal up from a fast request until the bridge releases its teleport. */
	void PublishFastPortal(bool bHaveTeleport, const FAcTeleportState& Teleport, double Now);
	uint32 DestLandblock = 0;
	uint32 DestCellId = 0;
	bool   bDestIndoors = false;
	uint32 CoveringHoldTicks = 0;
	double HoldStartSeconds = 0.0;
	uint32 TunnelFrameCount = 0;     // variable-duration portal-tunnel performance sample
	uint32 TunnelFramesBelow30 = 0;
	uint32 TunnelFramesBelow45 = 0;
	double TunnelFrameSeconds = 0.0;
	double TunnelWorstFrameSeconds = 0.0;
	uint32 TunnelWorldFrames = 0;    // sampled frames that also rendered the covered world
	double TunnelWorldFrameSeconds = 0.0;
	uint32 TunnelPsoHitchesAtStart = 0; // the engine's running graphics + compute PSO hitch count
	double TunnelPerfStartSeconds = 0.0;
	double TunnelWallSeconds = 0.0;
	bool   bTunnelPerfFrozen = false;
	bool   bTunnelPerfLogged = false;
	/** Restart the tunnel performance sample at StartSeconds. */
	void ResetTunnelPerf(double StartSeconds);

	// Teleport-seq edge latch (mirrors the bridge one-shot channels): the first observation
	// only records the seq so an in-progress transition present at attach never starts a
	// phantom hold; a later change begins a real one.
	uint32 LastTeleportSeq = 0;
	uint32 LastHibernatedAckCellId = 0;
	bool   bSeqInit = false;

	// Frame-to-frame landblock tracking, so the fade can start on the reposition jump (before
	// the client's ack) rather than only when the bridge starts withholding -- hides the pop-in.
	uint32 LastLandblock = 0;
	bool   bHaveLastLandblock = false;
	bool   bWarpStateInit = false; // suppress a phantom outbound edge when attaching mid-warp
	// Unlike the per-transition fields above, this survives OnBridgeLost at the first out-of-world frame. Remembering that such a frame was actually observed lets
	// the next in-world frame play portal space for character-select -> world, without showing a phantom
	// transition when UE merely attaches to a client that was already in-world.
	bool   bObservedOutOfWorld = false;
	uint32 ConsecutiveOutOfWorldFrames = 0;
};
