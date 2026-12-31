#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "AcDomain.h"
#include "AcNativePaletteStamps.h"
#include "AcBridgeSubsystem.generated.h"

class FAcBridgeInputWriter;
class FAcBridgeReader;
class FAcWorldHibernateRenderer;
enum class EAcWorldHibernateRendererPhase : uint8;
class UAcAssetLibrary;
class UAcLobbyDomain;
class UAcCharacterPresentationDomain;
class UAcObjectMirror;
class UAcCharacterSceneDomain;
class UAcTeleportGate;
class UAcPresentationFrameDomain;
class UAcRuntimeContentCacheDomain;
class UAcRuntimeSkeletalCacheDomain;
class UAcWorldStreamer;
class UAcSurfaceResponseDomain;
class UAcBridgeInput;
class UAcCameraDomain;
class UAcUiModel;
class UAcUiInventoryModel;
class UAcInventoryDomain;
class UAcCraftingDomain;
class UAcCraftingModel;
class UAcCharacterDomain;
class UAcCharacterModel;
class UAcTitleDomain;
class UAcTitleModel;
class UAcHousingDomain;
class UAcHousingModel;
class UAcLinkStatusDomain;
class UAcLinkStatusModel;
class UAcPreWorldDomain;
class UAcPreWorldModel;
class UAcSocialDomain;
class UAcSocialModel;
class UAcMagicDomain;
class UAcMagicModel;
class UAcJournalDomain;
class UAcJournalModel;
struct FAcWorldPickReport;
namespace AcWorldPick
{
	enum class EPurpose : uint8;
}

/**
 * Composition root + frame pump for the AC bridge mirror (ADR 0010): owns the shared-memory
 * reader lifecycle, frame acquisition/validation/writer liveness, the UE-owned follow camera,
 * and one Tick() that copies the active frame once, builds an FAcFrameContextV2, and dispatches
 * to the registered feature domains in registration order. The feature work itself (asset
 * resolution, the live object mirror, world streaming, lighting, the Decal overlay composite,
 * D3DService markers) lives in the UAcDomain subclasses.
 */
UCLASS()
class ACBRIDGE_API UAcBridgeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ USubsystem
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	//~ FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/** The third-person follow camera actor, or null (defined in .cpp; needs ACameraActor). */
	AActor* GetFollowCameraActor() const;
	/** Internal domain seam: the camera domain consumes the UE-owned input state. */
	UAcBridgeInput* GetInputSource() const { return Input; }
	/** The input source's bridge writer, or null without one. Callers that only write need not include AcBridgeInput.h. */
	FAcBridgeInputWriter* GetInputWriter() const;
	/** The active backend's reader (may be null before Initialize / after Deinitialize).
	 * Domains read the channels the backend publishes through this. */
	FAcBridgeReader* GetReader() const { return Reader; }

	/** The UI-model domain (ADR 0013): the versioned Blueprint mod API that HUD panels bind to.
	 *  Null before Initialize. Defined in the .cpp (needs the UAcUiModel type). */
	UAcUiModel* GetUiModel() const;
	/** ADR 0017 inventory read model, owned by the inventory domain. */
	UAcUiInventoryModel* GetInventoryModel() const;
	/** Internal ADR 0017 orchestration seam for editor/live-certification tooling. */
	UAcInventoryDomain* GetInventoryDomain() const;
	/** ADR 0040 passive UST session and staging owner. */
	UAcCraftingModel* GetCraftingModel() const;
	UAcCraftingDomain* GetCraftingDomain() const;
	/** ADR 0018 immutable character read model. */
	UAcCharacterModel* GetCharacterModel() const;
	/** Internal ADR 0018 character domain seam. */
	UAcCharacterDomain* GetCharacterDomain() const;
	/** ADR 0036 immutable native-title model and operation owner. */
	UAcTitleModel* GetTitleModel() const;
	UAcTitleDomain* GetTitleDomain() const;
	/** ADR 0038 immutable authoritative property model and owner. */
	UAcHousingModel* GetHousingModel() const;
	UAcHousingDomain* GetHousingDomain() const;
	/** ADR 0039 immutable native server-link model. */
	UAcLinkStatusModel* GetLinkStatusModel() const;
	UAcLinkStatusDomain* GetLinkStatusDomain() const;
	/** ADR 0020 immutable pre-world roster model. */
	UAcPreWorldModel* GetPreWorldModel() const;
	/** Internal ADR 0020 pre-world orchestration seam. */
	UAcPreWorldDomain* GetPreWorldDomain() const;
	/** Portal space, which every HUD panel asks each frame. */
	const UAcTeleportGate* GetTeleportGate() const { return PortalGate; }
	/** ADR 0034 immutable Social read model. */
	UAcSocialModel* GetSocialModel() const;
	/** Internal ADR 0034 Social domain seam. */
	UAcSocialDomain* GetSocialDomain() const;
	/** ADR 0035 immutable Magic read model and domain seam. */
	UAcMagicModel* GetMagicModel() const;
	UAcMagicDomain* GetMagicDomain() const;
	/** ADR 0037 immutable Contracts model and Journal-window domain seam. */
	UAcJournalModel* GetJournalModel() const;
	UAcJournalDomain* GetJournalDomain() const;
	/** Harness/editor introspection for the most recently accepted frame. */
	bool IsBridgeConnected() const;
	bool SelectSessionContent(const FString& DatDirectory, bool bUseNativeOverlay, FString& OutError);
	FString GetWorldBackend() const;
	FString GetOpenedSectionName() const;
	uint64 GetLastAcceptedFrameIndex() const { return LastFrameIndex; }
	uint32 GetLastPublishedObjectCount() const { return LastPublishedObjectCount; }
	uint32 GetLastPublishedPlayerId() const { return LastPublishedPlayerId; }
	bool WasLastFrameInWorld() const { return bLastFrameInWorld; }
	/** Read-only view of the current tick's copied in-world frame, or null when out of world. */
	const struct AcBridgeFrame* GetLastInWorldFrame() const;

	/** Hibernate or restore 3D world presentation while keeping sim, network, UI and Decal/VTank alive (#8437). */
	void SetWorldPresentationHibernated(bool bHibernated);
	bool IsWorldPresentationHibernated() const { return bWorldPresentationHibernated; }
	EAcWorldHibernateRendererPhase GetWorldHibernateRendererPhase() const;

	/** Publish a verified one-shot animation-emote KEY motion id. No key binding is added. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestAnimationEmote(int64 MotionId);

	/** Publish a one-shot spell-cast request by AC spell id (v26). No key binding and no
	 *  hard-coded spell -- the caller supplies the id. The server accepts the cast only from
	 *  a settled MAGIC stance; this only requests the cast. Returns false for a 0/invalid id. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestSpellCast(int64 SpellId);

	/** Select an active-tab spell favorite through the client-authoritative v34 path. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestSpellSelection(int64 SpellId);
	/** Correlated favorite select+cast; native selection failure suppresses the cast. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestFavoriteSpellCast(int64 SpellId);
	/** Client-authoritative combat-bar intents (v35). */
	bool RequestAttackPower(float Power);
	void SetCombatAttackHeld(int32 Height, bool bHeld);
	bool RequestChatCommand(const FString& Command, uint32 RecipientId = 0);
	bool RequestChatLinkClick(uint32 Id, const FString& Text);
	bool RequestChatCoordinateClick(double NorthSouth, double EastWest);

	/** Publish that UE finished streaming a teleport destination landblock (v27, ADR 0012):
	 *  the bridge releases the withheld load-complete ack. Called by the teleport-gate domain,
	 *  which owns the detection + hold; forwards to the input writer's ue_ready channel. */
	void PublishStreamReady(uint32 Landblock);
	/** Hold the v167 fast-portal level (the teleport gate's survey teleports); false when not written. */
	bool SetFastPortal(bool bEnabled);

	/** Issue a one-shot object command (Verb = AcUseVerb: select / examine / use) for an AC object
	 *  id, through the client's own gated path. Used by the UI-model domain's action wrappers so mod
	 *  widgets never touch a raw memory/protocol surface. ObjectId 0 is valid only for select
	 *  (deselect). Fire on user intent, never per-frame. */
	void SendObjectCommand(uint32 Verb, uint32 ObjectId);

	/** Internal presentation seam shared by click/use and cursor hover. Returns the AC object id
	 *  under Mattekar's own cursor ray, or 0 when no mirrored object is pickable. OutReport, when
	 *  given, receives every object the pick weighed and why (the ac.PickDebug display). While an item
	 *  is armed for a targeted use (a healing kit), both pick as its click does: the player's own body
	 *  under the cursor first (#7464). */
	uint32 PickUseTargetUnderCursor(uint32 PlayerObjectId, FAcWorldPickReport* OutReport = nullptr) const;
	uint32 PickUseTargetAtScreenPosition(uint32 PlayerObjectId, const FVector2D& ScreenPosition,
		FAcWorldPickReport* OutReport = nullptr) const;
	/** Pick a non-self creature/player at an explicit Slate screen position. Drag/drop owns
	 * the pointer, so the player controller's cached mouse position is stale during this call. */
	uint32 PickInventoryGiveTargetUnderCursor(
		uint32 PlayerObjectId, const FVector2D& ScreenPosition) const;
	/** #3490: the object a world drag starts on, picked as a click there would pick it (0: none). */
	uint32 PickWorldObjectAt(uint32 PlayerObjectId, const FVector2D& ScreenPosition) const;
	/** #3499: whether the player's own visible geometry is under ScreenPosition with nothing hit in
	 *  front of it (a world object dropped onto the character). The click pick defers the player to
	 *  anything near the cursor, so it cannot answer this. */
	bool IsPlayerAt(uint32 PlayerObjectId, const FVector2D& ScreenPosition) const;

	/** Find a registered domain by class (ADR 0010): a linear scan over the small ordered
	 *  Domains array -- called at Initialize and from editor tooling, not per-object. */
	template <typename T>
	T* GetDomain() const
	{
		for (UAcDomain* D : Domains)
		{
			if (T* Typed = Cast<T>(D))
			{
				return Typed;
			}
		}
		return nullptr;
	}

	/** ADR 0033 P3 envcells: the runtime-content cache instance dedicated to the EnvCell shape
	 *  corpus. It is a second UAcRuntimeContentCacheDomain, so GetDomain<> (which returns the first
	 *  match -- the setup-mesh cache) cannot address it; the asset library takes it from here. */
	UAcRuntimeContentCacheDomain* GetRuntimeEnvCellCache() const { return RuntimeEnvCellCache; }
	/** ADR 0033 P3 effects/particles: the third dedicated static-content cache, holding the particle
	 *  GfxObj mesh corpus. Like the envcell cache it is a further UAcRuntimeContentCacheDomain that
	 *  GetDomain<> cannot address; the asset library takes it from here. */
	UAcRuntimeContentCacheDomain* GetRuntimeParticleCache() const { return RuntimeParticleCache; }
	/** ADR 0033 P3 Interface Art: the fourth dedicated static-content cache, holding the spell-icon
	 *  ACTX corpus. Unlike the mesh caches above it serves standalone runtime textures (the by-key
	 *  texture path), not bound meshes; the asset library takes it from here. */
	UAcRuntimeContentCacheDomain* GetRuntimeSpellIconCache() const { return RuntimeSpellIconCache; }
	/** ADR 0033 P3 Interface Art: the fifth dedicated static-content cache, holding the item-icon
	 *  ACTX corpus (the full 0x06 namespace). Also a standalone by-key texture cache; addressed here. */
	UAcRuntimeContentCacheDomain* GetRuntimeItemIconCache() const { return RuntimeItemIconCache; }
	/** Issue #1437: a dedicated static-content cache holding the celestial-art ACTX corpus
	 *  (the sun/moon disc textures keyed by GfxObj DID). A standalone by-key texture cache like
	 *  the icon caches; the asset library takes it from here to resolve the published sky bodies. */
	UAcRuntimeContentCacheDomain* GetRuntimeCelestialArtCache() const { return RuntimeCelestialArtCache; }

	/** Moves the world's origin to Frame's player or camera when that is far from it. Before any place in Unreal's
	 *  coordinates is worked out for the frame: one from before the move is kilometres off after it. */
	void RebaseForFrame(const struct AcBridgeFrame& Frame);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcOriginalViewNativePresentationTest;
#endif

	/** Shared cursor-ray picker (rules in AcWorldPick.h); Purpose decides which objects count and
	 * where the player ranks (AcWorldPick::EPurpose). */
	uint32 PickTargetUnderCursor(uint32 PlayerObjectId, AcWorldPick::EPurpose Purpose,
		const FVector2D* ScreenPosition, FAcWorldPickReport* OutReport) const;
	/** The cursor's pick: a targeted use's while an item is armed, else a click's. */
	AcWorldPick::EPurpose GetCursorPickPurpose() const;

	/** Registered feature domains (ADR 0010): the registration list IS the tick-order contract,
	 *  and also the dependency order (a domain may only depend on earlier-registered domains).
	 *  The bridge-independent provider prefix ticks before frame acquisition; the remaining
	 *  domains tick after a frame validates. All domains deinitialize in reverse order. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcDomain>> Domains;

	/** Bridge-independent provider prefix. It must drain archive work and participant prepares
	 *  even while shared memory is absent, while retaining the first two slots in domain order. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeContentCache;

	/** ADR 0033 P3 provider prefix companion: the editorless runtime-skeletal cache. Like the
	 *  static runtime cache it drains worker prepares and bounded game-thread commits before every
	 *  world consumer, and the character presentation domain advertises its typed service only
	 *  after this cache opens the validated skeletal archive. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeSkeletalCacheDomain> RuntimeSkeletalCache;

	/** ADR 0033 P3 provider prefix companion: the runtime-content cache dedicated to the EnvCell
	 *  shape corpus (a second UAcRuntimeContentCacheDomain, keyed by shapeKey). Registered after the
	 *  setup-mesh cache so GetDomain<> still returns that one; addressed via GetRuntimeEnvCellCache. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeEnvCellCache;

	/** ADR 0033 P3 provider prefix companion: the runtime-content cache dedicated to the particle
	 *  GfxObj mesh corpus (a third UAcRuntimeContentCacheDomain, keyed by GfxId). Registered after the
	 *  setup-mesh cache so GetDomain<> still returns that one; addressed via GetRuntimeParticleCache. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeParticleCache;

	/** ADR 0033 P3 provider prefix companion: the runtime-content cache dedicated to the spell-icon
	 *  ACTX corpus (a fourth UAcRuntimeContentCacheDomain, keyed by icon DID). It serves the
	 *  standalone by-key texture path rather than bound meshes. Registered after the setup-mesh cache
	 *  so GetDomain<> still returns that one; addressed via GetRuntimeSpellIconCache. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeSpellIconCache;

	/** ADR 0033 P3 provider prefix companion: the runtime-content cache dedicated to the item-icon
	 *  ACTX corpus (a fifth UAcRuntimeContentCacheDomain, keyed by icon DID; the full 0x06 namespace).
	 *  Another standalone by-key texture cache; addressed via GetRuntimeItemIconCache. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeItemIconCache;
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeCelestialArtCache; // issue #1437 sun/moon disc corpus

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> AssetLibrary;

	/** ADR 0054: the built-in server lobby. Bridge-independent like the providers (it is up while no client
	 *  is), so it ticks in the prefix rather than the dispatch, and it gates the reader's connect. */
	UPROPERTY(Transient)
	TObjectPtr<UAcLobbyDomain> Lobby;

	/** Build the frame context and TickDomain every registered domain, in order. Called from the
	 *  in-world path and (bInWorld=false, defaults for the rest) from the stall/out-of-world early
	 *  returns. bIndoors is the overworld-suppressed flag (enclosed dungeon); bInEnvCell is the raw
	 *  player-in-EnvCell flag (surface building or dungeon); bHavePlayerLandblock/PlayerLandblock/
	 *  PlayerCellId/SeenLandblocks are the player-derived streaming inputs. All are computed by
	 *  the pre-dispatch player pre-scan in Tick (ADR 0010 P6; pre-extraction the inline mirror
	 *  loop computed them) with semantics identical to that loop; the object mirror, world
	 *  streamer, and lighting controller consume them (see FAcFrameContextV2). SeenLandblocks
	 *  points at a Tick-local set (this tick only). */
	void DispatchDomains(const struct AcBridgeFrame* Frame, UWorld* World, float DeltaTime,
		bool bInWorld);
	/** While ac.domains.Profile is on: each domain's summed tick time (ms) and the dispatches counted, for the mean
	 *  logged when it is turned off (#6004). */
	TMap<FName, double> DomainProfileTotalsMs;
	double DomainProfileDispatchTotalMs = 0.0;
	int32 DomainProfileDispatches = 0;
	/** Log the window's per-domain means, largest first, and start a new window. */
	void LogDomainProfileSummary();
	/** While ac.domains.Profile is on: each synchronous package load is logged with the domain ticking then. */
	void SetSyncLoadLogging(bool bEnable);
	FDelegateHandle SyncLoadLogHandle;
	FName ProfiledDomain;

	UPROPERTY(Transient)
	TObjectPtr<UAcPresentationFrameDomain> PresentationFrame;

	/** The world behind character select (#9476). */
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterSceneDomain> CharacterScene;

	UPROPERTY(Transient)
	TObjectPtr<UAcTeleportGate> PortalGate = nullptr;

	/** ADR 0029 environment snapshot owner, cached for the transient frame-read freshness fence. */
	UPROPERTY(Transient)
	TObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse;

	/** The object-mirror domain (ADR 0010 P6; cached at Initialize so the periodic status log /
	 *  stall warning / dev screenshot read its actor counts without per-tick GetDomain scans). */
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror;

	/** Cached at Initialize for cursor picking, which asks it for Restored outfits' per-bone boxes. */
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterPresentationDomain> CharacterPresentation = nullptr;

	/** The world-streaming domain (ADR 0010 P5; cached at Initialize so the periodic status
	 *  log reads its actor counts without per-tick GetDomain scans). */
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer;

	/** Run every domain's OnBridgeLost (each reaps its own actors, in registration order) and
	 *  tear down the follow camera. Called on a lost or stalled writer, Deinitialize, and once
	 *  on leaving the world (not on every out-of-world frame). */
	void DestroyAllMirrored();

	/** Handle a mirrored writer whose frame_index has gone idle past WriterStallTimeoutSeconds:
	 *  hold a still-alive (merely GPU-starved) writer, or tear down a genuinely gone one. Tick
	 *  always returns after this. DispatchMsAccum receives the bInWorld=false dispatch time for
	 *  the tick profile. (#1442) */
	void HandleStalledWriter(struct AcBridgeFrame* Frame, class UWorld* World, float DeltaTime,
		uint32 ObservedBridgeEpoch, double Now, bool bTickProfile, double& DispatchMsAccum);

	// Tick phases, called only from Tick in this order (each at most once per tick).
	friend class FAcNativeLogoutWorldSourceSyncTest;
	friend class FAcEntryFromCharacterSceneTest;
	friend class FAcWeatherArrivalTest;
	friend struct FAcNativeDecalChoiceTestAccess;
	/** Pump the bridge-independent provider prefix (runtime caches, asset library) before the
	 *  reader gate. OutProvidersMs receives its wall time for the tick profile. */
	void TickProviderPrefix(float DeltaTime, bool bTickProfile, double& OutProvidersMs);
	/** Called while the reader is disconnected: throttled reopen, protocol guard, writer
	 *  quarantine and connect-time identity capture. False means Tick returns now. */
	bool TryConnectReader(struct AcBridgeFrame* Frame, bool bTickProfile, double& ReadMsAccum);
	/** Copy the active frame; on failure handle the lost/unsettled section. False means Tick
	 *  returns now. */
	bool TryReadFrame(struct AcBridgeFrame* Frame, bool bTickProfile, double& ReadMsAccum);
	/** Out-of-world frame: bInWorld=false dispatch, reap mirrored actors on the first such frame
	 *  only, drain latched clicks. Tick always returns after this. */
	void HandleOutOfWorldFrame(struct AcBridgeFrame* Frame, class UWorld* World, float DeltaTime,
		bool bTickProfile, double& DispatchMsAccum);
	/** Post-dispatch: publish the latched select/use/examine object commands for this tick. */
	void PublishLatchedObjectCommands(const struct AcBridgeFrame* Frame);
	/** #8422: throttled log of why a world select/use click picked no object (cursor, viewport,
	 *  mouse-look/orbit state, nearest candidates). Reuses DebugReport when the pick already made one. */
	void LogEmptyClickPick(uint32 PlayerObjectId, const FAcWorldPickReport* DebugReport) const;
	/** Post-dispatch diagnostics (AcBridgeSubsystemDiagnostics.cpp): the throttled 2 s status
	 *  line, and the dev-only AC_SCREENSHOT one-shot. */
	void LogPeriodicStatus(const struct AcBridgeFrame* Frame);
	void TickDevScreenshot(double Now);

	/** Re-center the world origin on the view (UWorld::SetNewWorldOrigin) when it drifts past the
	 *  ac.ShadowRebaseThresholdM radius. Called once per frame BEFORE any placement (the inline
	 *  object/camera code and every dispatched domain place through AcUtil::AcWorldToUe, which
	 *  subtracts World->OriginLocation); the engine shifts all existing actors, preserving their
	 *  absolute positions while shrinking the numeric coords near the camera so dynamic shadows
	 *  render. CSM shadow-map precision fails ~20km+ from the origin and AC coords reach ~32-49km.
	 *  No-op on worlds that reject rebasing. */
	void MaybeRebaseWorldOrigin(const FVector& AnchorAcWorldMeters, const AcBridgeFrame& Frame);

	/** Plain (non-UObject) backend reader. */
	FAcBridgeReader* Reader = nullptr;
	/** Ordered renderer CVar / world-rendering hibernation controller (#8437). */
	FAcWorldHibernateRenderer* HibernateRenderer = nullptr;
	bool bWorldPresentationHibernated = false;

	/** UE-side input source: Enhanced Input -> AcInput in shared memory (write-back). */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeInput> Input;

	/** Scratch buffer for the active frame copy (~512 KB); sized at Initialize.
	 *  Over-aligned (16) so the reinterpret_cast to AcBridgeFrame (8-byte field)
	 *  is well-defined rather than relying on the default allocator's alignment. */
	TArray<uint8, TAlignedHeapAllocator<16>> FrameBuffer;
	/** What FrameBuffer's palette slots hold. */
	FAcNativePaletteStamps FrameBufferPalettes;
	TArray<uint8, TAlignedHeapAllocator<16>> AnimationPartBuffer;
	TArray<uint8, TAlignedHeapAllocator<16>> TranslucencyBuffer;
	TArray<uint8, TAlignedHeapAllocator<16>> AttachmentBuffer;

	/** Throttle for reconnect attempts while the bridge is absent. */
	double NextOpenAttemptSeconds = 0.0;

	/** Last (magic << 32 | version) pair the protocol-mismatch guard logged an Error
	 *  for, so the periodic recheck doesn't repeat the same log line. 0 = none yet
	 *  (a real observed mismatch always has nonzero bits). */
	uint64 LastMismatchLoggedKey = 0;

	/** Throttle for the periodic status log. */
	double NextLogSeconds = 0.0;

	/** Tick-gap diagnostic (issue #1186): when this subsystem's last tick ENDED and on which
	 *  engine frame. A gap before the next tick is logged on resume, and the engine-frame delta
	 *  separates two very different things: the engine loop completed no frame either (game
	 *  thread blocked or waiting), or the world simply was not ticked while the engine loop kept
	 *  running -- a paused world, or (editor only) Slate's responsive-mode throttle, which skips
	 *  the PIE tick and viewport draw for as long as a window is being moved or resized or a
	 *  mouse button is held on an editor widget. The second form leaves the same hole in the
	 *  periodic status line as a stall and was misdiagnosed as one. */
	double LastTickSeconds = 0.0;
	uint64 LastTickEngineFrame = 0;
	/** Warn if the previous tick ended too long ago; called first thing in Tick. */
	void NoteTickGap();

	/** Writer-liveness tracking: if frame_index stops advancing, the writer died
	 *  or froze, so we drop the mapping and reconnect. A dead writer's named
	 *  section can outlive the process while another reader still maps it; retain
	 *  the exact stalled producer identity so reconnect cannot replay that frame. */
	uint64 LastFrameIndex = 0;
	double LastFrameAdvanceSeconds = 0.0;
	uint32 QuarantinedWriterPid = 0;
	uint32 QuarantinedBridgeEpoch = 0;
	/** Zero is a legitimate quarantined frame index. bWriterQuarantined is the validity flag;
	 *  when identity is unreadable, another frame zero is intentionally held until it advances. */
	uint64 QuarantinedFrameIndex = 0;
	bool bWriterQuarantined = false;
	/** Identity of the writer instance for the current connection: the client pid and a
	 *  per-process-instance start token (its OS process creation time). Captured once per
	 *  connection (in the reconnect block), before any frame is mirrored. When frame_index stalls,
	 *  a live process with a MATCHING token is merely GPU-starved and the mirror is held; a dead
	 *  pid or a reused pid (a different process at the same pid, so a different token) is a real
	 *  loss and tears down. A genuine loss reconnects and re-captures; 0 = unknown (the connect-time
	 *  OS query failed), which just disables holding for that connection. (#1442) */
	uint32 MirroredWriterPid = 0;
	uint64 MirroredWriterStartToken = 0;
	/** Throttles for the writer-stall path (#1442): how often the OS process-liveness probe runs,
	 *  and how often the "writer starved, holding" line is logged, while a live-but-blocked writer
	 *  is being held. */
	double NextWriterLivenessProbeSeconds = 0.0;
	double NextWriterStarvedLogSeconds = 0.0;
	uint32 LastPublishedObjectCount = 0;
	uint32 LastPublishedPlayerId = 0;
	bool bLastFrameInWorld = false;
	/** The out-of-world teardown already ran since the last in-world frame (HandleOutOfWorldFrame). */
	bool bOutOfWorldTornDown = false;

	/** Dev one-shot screenshot (only when env AC_SCREENSHOT is set). */
	double FirstMirrorSeconds = 0.0;
	bool bScreenshotDone = false;

#if WITH_EDITOR
	void HandlePrePieEnded(bool bIsSimulating);
	FDelegateHandle PrePieEndedHandle;
#endif
};
