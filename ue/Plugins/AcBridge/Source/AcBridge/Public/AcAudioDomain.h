#pragma once

#include "CoreMinimal.h"
#include "AudioDeviceHandle.h" // Audio::FDeviceId
#include "Engine/StreamableManager.h"
#include "AcDomain.h"
#include "AcAmbientScheduler.h"
#include "AcAudioPresentationPolicy.h"
#include "AcRetailUserPreferences.h"
#include "AcFaithfulVoiceRing.h" // PR-E: section-8 rotating-cursor ring (plain struct, holds TWeakObjectPtr)
#include "AcDiagnosticHistory.h"
#include "AcAudioDropWarning.h"
#include "AcAudioDomain.generated.h"

class FAcBridgeReader;
class UUserWidget;
class UWidget;

/** Native Mattekar trigger points bound to retail UI SoundTable 0x2000004B. */
UENUM(BlueprintType)
enum class EAcInterfaceSoundCue : uint8
{
	TeleportEnter,
	TeleportExit,
	DialogQuery,
	GeneralError,
	TransientMessage,
	InventoryPickup,
	InventoryDrop,
	InventoryInvalidDrop,
	ButtonPress,
	SliderRelease,
	Count UMETA(Hidden),
};

/** Modern concurrency class of a voice, from its retail SoundType (#1498). Higher outranks lower. */
enum class EAcVoiceClass : uint8
{
	Idle,        // idle vocalization, locomotion, ambient loops -- the bulk of a crowded room
	Normal,      // untyped plays and anything not classed below
	Interaction, // doors, lockpicking, create/destroy, lifestone, login/logout
	Combat,      // attacks, swings, impacts, wounds, deaths, projectiles, spell launch/buff cues
};

/** Modern reverb environment around the listener (#1567), from the frame's interior classification. */
enum class EAcReverbEnvironment : uint8
{
	Outdoor,  // not in an EnvCell
	Building, // an EnvCell that sees outside (houses, shops)
	Dungeon,  // an enclosed EnvCell (overworld suppressed)
};

class UAcBridgeSubsystem;
class UAcObjectMirror;
class UAcCameraDomain;
class UAcWeatherDomain;
class UAcSurfaceResponseDomain;
class UAcWorldStreamer;
class UAcSoundRegistry;
class UMattekarRenditionSubsystem;
class IMattekarRenditionParticipant;
class FAcAudioRenditionParticipant;
class UAcWeatherAudioRenderer;
class UAcShoGateBellAudio;
class UAcSurfAudio;
class UAcFreshwaterAudio;
class UAcWadingAudio;
class UAcWinterAudio;
class UAcSpringDawnAudio;
class UAcSpringPetalDomain;
class UAcCharacterPresentationDomain;
struct FAcFootfall;
namespace AcWindGust { struct FState; }
class UAcSeasonDomain;
class UAcWaterDomain;
class UAcAssetLibrary;
enum class EMattekarRenditionChoiceV1 : uint8;
class USoundWave;
class USoundClass;
class USoundSubmix;
class USubmixEffectReverbPreset;
class UAudioComponent;
class APlayerController;
class UAcRuntimeSoundWave;
class FAcRuntimeContentArchive;
struct FMattekarRenditionAssetResolution;
struct FAcAudioControlState;
struct FAcSoundRingStats;
struct AcSoundEvent;
enum class EMattekarRepresentationFallbackReason : uint8;

/**
 * ADR 0025 -- UAcAudioDomain. Mattekar owns the complete soundscape: the client stays trigger
 * authority while the bridge suppresses client DirectSound and publishes each sound DECISION as an
 * event (protocol v62); this domain is the UE consumer that will render every sound the player
 * hears, replacing the P2 MCP test driver.
 *
 * PR-A scope (this file): the domain skeleton + protocol I/O only. It reads the AcAudioControl
 * snapshot and DRAINS the sound-event ring each tick (maintaining the epoch/seq baseline and the
 * transport/reader loss counters), but REQUESTS NO MODE -- so the client keeps emitting audio and
 * nothing is rendered yet. The bus graph, DID->USoundWave resolution, emitter playback, the REPLAY
 * ownership flip, and readiness gating land in PR-B..PR-C.
 *
 * Registered immediately after UAcSurfaceResponseDomain (ADR 0010 backward-only rule): it reads
 * UAcObjectMirror (emitter transforms), UAcCameraDomain (listener pose), and UAcWeatherDomain /
 * UAcSurfaceResponseDomain (weather seam + shelter) -- all registered before it.
 */
UCLASS()
class ACBRIDGE_API UAcAudioDomain : public UAcDomain
{
	GENERATED_BODY()
public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/**
	 * True only when the currently audible owner has a certified mode transaction: full REPLAY
	 * readiness while Mattekar renders, or reduced EMITTING readiness while Original View lets the
	 * client emit directly.
	 */
	bool IsAudioReady() const { return bAudioReady; }
	/** True only for the exact certified REPLAY state from which Original View may start. */
	bool IsReplayReadyForOriginalView() const;
	/** Read-only, machine-parseable detail for readiness diagnostics. */
	FString DescribeOwnershipReadiness() const;
	/**
	 * #8949: whether the native backend may arm its audio owner. Native has no client audio to fall back to, so a
	 * registry prewarm that settled incomplete (the player's DATs lack some registry waves, or the sound archive is
	 * missing, or no registry at all) arms anyway and plays what resolves, where retail keeps the client emitting
	 * instead. It still waits while loads are in flight or the cookless sweep is running (that sweep always ends,
	 * complete, failed or timed out), so the first sounds of a session are not dropped as unresolved.
	 */
	static bool IsNativeArmable(bool bBusGraph, int32 PendingLoads, bool bCooklessPrewarmRunning);
	/** Whether the cookless registry sweep is still to settle; a cooked prewarm settles once its loads land. */
	static bool IsCooklessPrewarmRunning(bool bCookless, bool bHasRegistry, bool bRequested, bool bFailed,
		int32 ResidentWaves, int32 RegistryWaves);
	/** #8949: the audio owner for a /bug report's tags: its state, registry residency and whether the archive bound. */
	FString DescribeOwnerForReport() const;
	FString DescribeRegistryForReport() const;
	/**
	 * The newest Limit voices this domain routed, oldest first, as `audio_voice_events {json}`: each with its
	 * Wave DID, emitter, flags and terminal disposition. ac.audio.Events prints it; the scene diff reads it (#7225).
	 */
	FString DescribeVoiceHistory(int32 Limit) const;
	/** One wave's measured loud-part level and the Remastered trim it plays at, or the Limit loudest measured. */
	FString DescribeLoudness(uint32 Did, int32 Limit) const;
	/** Reset the bounded live P5 certification counters without disturbing lifetime diagnostics. */
	void BeginCertificationWindow();
	/** Drive one ambient and one interface event across the committed live presentation boundary. */
	bool InjectCertificationBoundaryMatrix();
	/**
	 * Reserve the generation-tagged Original View audio cut and fence the current audio command
	 * stream without changing routing or gain. The caller commits only when the fresh client frame
	 * and this command fence are both ready.
	 */
	bool PrepareOriginalViewPresentation(uint32 ModeGeneration);
	/** Confirm the fenced Original View preparation while REPLAY remains the audio owner. */
	bool AdvanceOriginalViewPresentation(uint32 ModeGeneration);
	bool IsOriginalViewPresentationPrepared(uint32 ModeGeneration) const;
	bool IsPresentationPreparePending() const { return PresentationPrepareFence != nullptr; }
	/** Switch new-event routing at the visual cut and begin the bounded equal-power crossfade. */
	bool CommitOriginalViewPresentation(uint32 ModeGeneration);
	/** Cancel a pending entry or begin the inverse crossfade. Always fail-safe toward Remastered. */
	bool CommitRemasteredPresentation(uint32 ModeGeneration);
	/** The emulated view has no audio handoff to a retail window. Change routes at its visual cut. */
	void CommitEmulatedPresentation(EAcAudioPresentation Target, uint32 ModeGeneration);
	EAcAudioPresentation GetPresentationTarget() const { return PresentationPolicy.GetTarget(); }
	uint32 GetPresentationGeneration() const { return PresentationPolicy.GetCommittedGeneration(); }
	float GetRemasteredPresentationGain() const { return PresentationPolicy.GetRemasteredGain(); }
	float GetOriginalViewPresentationGain() const { return PresentationPolicy.GetOriginalViewGain(); }

	// --- diagnostics (PR-A verification / MCP cross-check) ---
	uint64 GetEventsDrained() const { return EventsDrained; }
	uint64 GetTransportLoss() const { return TransportLoss; }
	uint64 GetBackstopCount() const { return BackstopCount; }
	uint64 GetNestedCount() const { return NestedCount; }
	uint32 GetControlGeneration() const { return LastGeneration; }
	uint32 GetControlEpoch() const { return LastEpoch; }
	uint32 GetControlFlags() const { return LastFlags; }
	uint32 GetControlFaultCode() const { return LastFaultCode; }
	uint32 GetControlAckedMode() const { return LastAckedMode; }
	uint32 GetControlAckedModeGen() const { return LastAckedModeGen; }
	uint32 GetControlCutoverSeq() const { return LastCutoverSeq; }
	bool   HaveControl() const { return bHaveControl; }

	/**
	 * Resolve a client Wave DID to its imported USoundWave (ADR 0025 P3 PR-B). Returns the wave
	 * only when it is already RESIDENT; otherwise it kicks a single async load and returns null (the
	 * caller drops that voice this frame -- the wave is resident on a later frame). A DID absent
	 * from the registry, or one whose soft ref resolves to nothing, is counted and never re-requested
	 * in a loop. NEVER performs a synchronous load, so it is safe on the audio tick. PR-C plays
	 * through this; PR-B exercises it via `ac.audio.ResolveTest`.
	 */
	USoundWave* ResolveSound(uint32 Did, bool bRetailOnly = false);
	/** Resolve the frozen Wave DID for one native UI cue. Returns 0 for an invalid enum value. */
	static uint32 GetInterfaceSoundDid(EAcInterfaceSoundCue Cue);
	/** Render one native UI cue through the Interface bus while Mattekar owns audio. */
	bool PlayInterfaceSound(EAcInterfaceSoundCue Cue);
	/**
	 * #8743: Find Target's alert, once on the Interface bus at Volume (0..1, under the effects and master volumes),
	 * while Mattekar owns the audio: Wave, or the default chime (a retail interface wave) when it is null. Never
	 * queued: an alert that cannot play now is dropped.
	 */
	bool PlayInterfaceAlert(USoundWave* Wave, float Volume);
	/** Play a stock client-local cue only when native Original View owns the audio. */
	bool PlayNativeOriginalViewInterfaceSound(EAcInterfaceSoundCue Cue);
	/** Bind generic button and slider cues for every control in a widget tree. */
	void BindInterfaceControls(UUserWidget* Widget);
	/**
	 * Bind one control's generic cue (a button's press, a slider's release; any other widget is
	 * left alone) through the audio domain of the control's world, when it has one. A kit control
	 * calls this when its Slate widget is built, so a control added after its panel was constructed
	 * has its cue with no tree walk (#2424).
	 */
	static void BindInterfaceControlInWorld(UWidget& Control);
	/** The audio domain of WorldContext's world (null without a world, a bridge or the domain). */
	static UAcAudioDomain* FindInterfaceAudio(const UObject& WorldContext);
#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: FindInterfaceAudio answers Domain for every world (null: the world's own again). */
	static void SetInterfaceAudioForTesting(UAcAudioDomain* Domain);
#endif
	/** World-free placement policy shared by runtime traces and the exhaustive P4 proof. */
	static void ComputeAmbientPlacementOffsets(const FAcAmbientPlayDecision& Decision, bool bInterior,
		FVector& OutCandidate, FVector& OutTraceStart, FVector& OutTraceEnd);

	// Resolver diagnostics (PR-B verification).
	uint64 GetSoundsResolved() const { return SoundsResolved; }
	uint64 GetSoundsPending() const { return SoundsPending; }
	uint64 GetSoundsMissing() const { return SoundsMissing; }
	bool   HasRegistry() const { return SoundRegistry != nullptr; }
	int32  GetRegistryEntryCount() const;

	/** The authored sound class for a bus ("World"/"Ambience"/"Weather"/"Interface"/"Music"/
	 *  "OriginalView"), or null if the graph is not loaded. PR-C routes voices to these. */
	USoundClass*  GetBusClass(FName Bus) const;
	USoundSubmix* GetBusSubmix(FName Bus) const;
	bool          HasBusGraph() const { return BusClasses.Num() == 6 && BusSubmixes.Num() == 6; }
	int32         GetBusCount() const { return BusClasses.Num(); }

	/**
	 * True when the production audio transaction is enabled for this session -- the `ac.audio.Suppress`
	 * bring-up switch, captured once at Initialize. P5F may temporarily transfer the audible owner to
	 * direct client EMITTING for Original View; changing the CVar itself at runtime remains inert.
	 */
	bool IsOwnershipLatched() const { return bOwnershipLatched; }

	// --- PR-C rendering diagnostics (live verification / MCP cross-check) ---
	uint64 GetVoicesRendered() const { return VoicesRendered; }
	uint64 GetVoicesCenter() const { return VoicesCenter; }        // explicit FROM_CENTER, 2D at listener
	uint64 GetVoicesClientResolved() const { return VoicesClientResolved; } // no emitter id; client pan/gain fallback
	uint64 GetEmitterLost() const { return EmitterLost; }          // nonzero object_id with no mirror or valid published position
	uint64 GetModeScopedDiscarded() const { return ModeScopedDiscarded; } // ambient/interface, discarded in Remastered
	uint64 GetPreCutoverDiscarded() const { return PreCutoverDiscarded; } // client-voiced (ordinal < baseline)
	uint64 GetOutOfWorldDropped() const { return OutOfWorldDropped; }     // owned events drained while out-of-world
	uint64 GetRetainDiscarded() const { return RetainDiscarded; }         // retained events dropped by a reset/reload
	uint64 GetDeviceDropped() const { return DeviceDropped; }             // voice not spawned (audio device disabled/declined)
	uint64 GetPolicyDropped() const { return PolicyDropped; }             // incoming voice culled by the per-bus cap / sec-8 ring (policy, not loss)
	uint64 GetPolicyEvicted() const { return PolicyEvicted; }             // an active voice stopped early to admit a stronger one
	int32  GetActiveVoiceCount(FName Bus) const;                          // live voices on a bus (diagnostics)
	uint64 GetFaithfulRendered() const { return FaithfulRendered; }       // voices accepted through the sec-8 ring (Faithful path)
	uint64 GetFaithfulDenied() const { return FaithfulDenied; }           // sec-8 ring denied the play (policy drop)
	int32  GetFaithfulRingOccupied() const { return FaithfulRing.OccupiedCount(); }
	uint64 GetLateEvents() const { return LateEvents; }            // frame_index already superseded at consumption
	uint64 GetHandoffFailures() const { return HandoffFailures; }  // pending-window overwrite/overflow
	uint32 GetRenderBaselineSeq() const { return RenderBaselineSeq; }
	uint32 GetOwnedModeGen() const { return OwnedModeGen; }
	uint64 GetMaxConsumerAgeFrames() const { return MaxConsumerAgeFrames; }
	bool   HasAmbientProfiles() const { return AmbientScheduler.IsLoaded(); }
	int32  GetAmbientProfileCount() const { return AmbientScheduler.GetStbSetCount(); }
	int32  GetAmbientDescriptorCount() const { return AmbientScheduler.GetDescriptorCount(); }
	int32  GetAmbientCurrentStb() const { return AmbientScheduler.GetCurrentStbIndex(); }
	uint64 GetAmbientDecisions() const { return AmbientDecisions; }
	uint64 GetAmbientRendered() const { return AmbientRendered; }
	uint64 GetAmbientTerrainUnavailable() const { return AmbientTerrainUnavailable; }
	uint64 GetAmbientProfileUnavailable() const { return AmbientProfileUnavailable; }
	uint64 GetAmbientPlacementHits() const { return AmbientPlacementHits; }
	uint64 GetAmbientPlacementFallbacks() const { return AmbientPlacementFallbacks; }
	uint64 GetInterfaceRendered() const { return InterfaceRendered; }
	uint64 GetInterfaceRejected() const { return InterfaceRejected; }
	const TCHAR* GetOwnershipStateName() const;

private:
	friend class FAcAudioRenditionParticipant;
	friend class FAcAudioNewNativeSessionTest;
	friend class FAcAudioPreWorldClickTest;
	friend class FAcAudioPortalCueViewSwitchTest;
	void RegisterRenditionParticipant();
	void UnregisterRenditionParticipant();
	void GetRenditionResidentKeys(TArray<uint64>& OutKeys) const;
	bool CaptureRenditionContinuity(TArray<uint8>& OutBytes) const;
	bool BuildWavePlan(uint32 Did, EMattekarRenditionChoiceV1 Requested,
		FSoftObjectPath& OutPath, FString& OutCandidateIdentity,
		uint64& OutCatalogEpoch, bool& bOutCatalogCandidate);
	// Cached sibling domains + owner (all register before this one; backward-only rule).
	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcObjectMirror> ObjectMirror;
	UPROPERTY(Transient) TObjectPtr<UAcCameraDomain> Camera;
	UPROPERTY(Transient) TObjectPtr<UAcWeatherDomain> Weather;
	UPROPERTY(Transient) TObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse;
	UPROPERTY(Transient) TObjectPtr<UAcWaterDomain> Water = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSeasonDomain> Season = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSpringPetalDomain> LeafSources = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterPresentationDomain> CharacterPresentation = nullptr; // the drawn step clock (#8649)
	UPROPERTY(Transient) TObjectPtr<UAcWorldStreamer> WorldStreamer;
	UPROPERTY(Transient) TObjectPtr<UAcAssetLibrary> Assets; // MPC_AcWeather, the wind the Sho gate bells ring in
	UPROPERTY(Transient) TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem;
	TSharedPtr<IMattekarRenditionParticipant> RenditionParticipant;

	// Ring-drain cursor + epoch baseline. Survives ordinary out-of-world ticks; re-baselined ONLY
	// by the reader's v62 epoch guard on an epoch change (a genuine reconnect always brings a new
	// epoch). OnBridgeLost deliberately does NOT reset it -- it fires on every out-of-world tick.
	uint32 SoundLastSeq = ~0u; // ~0u = "baseline on next read" sentinel
	uint32 SoundEpoch = 0;

	// Per-epoch tracking of the bridge's cumulative ring counters (reset to 0 on a reload), so the
	// domain accumulates their DELTAS. CounterEpoch names the epoch LastRing* belong to.
	uint32 CounterEpoch = 0;
	uint32 LastRingDropped = 0;
	uint32 LastRingBackstop = 0;
	uint32 LastRingNested = 0;

	// Cumulative diagnostics (not reflected; not persisted).
	uint64 EventsDrained = 0;
	uint64 TransportLoss = 0;  // producer `dropped` (capture-ring overflow) + reader lag/torn copy
	uint64 BackstopCount = 0;  // dispatch with no live context (defect)
	uint64 NestedCount = 0;    // context stack depth > 1 at dispatch (anomaly)

	// Last AcAudioControl snapshot (plain scalars so the .h stays UHT-safe -- no protocol header).
	bool   bHaveControl = false;
	uint32 LastGeneration = 0;
	uint32 LastEpoch = 0;
	uint32 LastFlags = 0;
	uint32 LastFaultCode = 0;
	uint32 LastAckedMode = 0;
	uint32 LastAckedModeGen = 0;
	uint32 LastCutoverSeq = 0;

	bool bAudioReady = false;

	// --- REPLAY/EMITTING ownership state machine (ADR 0025 P5F) ---
	// Off      : ownership not latched this session (ac.audio.Suppress == 0). Drain-and-discard; the
	//            client keeps emitting (PR-A behavior). Never requests a mode.
	// Idle     : latched, no active render baseline -- about to (re)issue a REPLAY request.
	// Pending  : REPLAY requested; RETAIN every drained event (never discard) until the arm token, then
	//            split at the baseline. A ring overwrite in this window fails the handoff.
	// Active   : baseline latched; render owned events (ordinal >= baseline). Rendering does NOT wait
	//            on RING_DRAINED (Remastered keeps playing through a drain stall); the CERTIFIED handoff
	//            (IsAudioReady) does.
	// DirectPending: EMITTING requested; REPLAY remains the audible owner until exact certification.
	// Direct   : client emits directly; UE drains every event but renders none.
	enum class EOwnership : uint8 { Off, Idle, Pending, Active, DirectPending, Direct };
	EOwnership Ownership = EOwnership::Off;
	bool bOwnershipLatched = false; // ac.audio.Suppress captured once at Initialize (one-way switch)
	bool bDirectEmissionDesired = false;
	uint32 OriginalViewPresentationGeneration = 0u;
	bool bDirectVoicesCleaned = false;

	// Snapshot re-taken on EVERY (re)request/retry (a retry must not reuse a stale G0 -- plan cutover
	// section): the control generation/epoch observed just before the request, and the domain-owned
	// AcAudioRequest.mode_gen in flight. The arm token is the EXACT next generation (BumpAudioModeGeneration(G0)).
	uint32 RequestBaseGen = 0;         // G0
	uint32 RequestEpoch = 0;           // expected_epoch
	uint32 RequestExpectedControlGen = 0;
	uint32 RequestedMode = 0;
	uint32 OwnedModeGen = 0;           // monotonic across resets; never reused
	double NextRequestSeconds = 0.0;   // reject/fault/safety re-request throttle

	// The render baseline: latched ONCE on the client-emitting->suppressed (OFF->ON) transition (the
	// arm token). An active-REPLAY re-drain (SAME epoch, NEW generation -- e.g. FAULT recovery) KEEPS
	// it and ignores the re-armed cutover; only a reload (epoch change) or a real teardown drops it.
	bool   bHaveBaseline = false;
	uint32 RenderBaselineSeq = 0;      // == suppress_cutover_seq at arm; render iff ordinal >= this
	uint32 RenderEpoch = 0;            // epoch the baseline belongs to
	uint32 RenderGeneration = 0;       // generation the baseline was armed under

	// A retained (ordinal, event) entry for the REPLAY_PENDING window, reduced to the scalar fields
	// the renderer needs so the header stays protocol-header-free (UHT-safe). ordinal = the ring
	// ordinal (drain FirstOrdinal + slot index); the event record itself carries no seq field.
	struct FAcSoundVoice
	{
		uint32 Ordinal = 0;
		uint64 FrameIndex = 0;   // client render-thread frame the sound DECISION was made on
		uint32 ObjectId = 0;     // CPhysicsObj id; 0 = entry exposed no emitter id (not necessarily centered)
		uint32 SoundId = 0;      // Wave DID (0x0A......); 0 only on a backstop dispatch
		uint32 Flags = 0;        // AcSoundEventFlags
		float  Volume = 0.0f;    // caller-authored pre-attenuation volume; 0 when the entry has no volume arg
		float  Priority = 0.0f;  // ring_priority: the value the funnel STORED in the slot (ADR arbitration
		                         // key -- strict <, larger wins); PR-D Modern policy + PR-E sec-8 ring
		int32  ClientPan = 0;    // PR-E Faithful: DirectSound hundredths-dB pan [-1500,+1500] (meaningless if AC_SOUND_3D)
		int32  ClientGain = 0;   // PR-E Faithful: DirectSound hundredths-dB gain (>= -5000)
		uint32 PresentationGeneration = 0; // generation stamped at CONSUMPTION (ADR sec 10 routing authority)
		bool   bOriginalView = false;       // destination stamped with the generation; never re-route in-flight
		bool   bCertificationBoundaryStimulus = false; // editor-only live P5 boundary drive
		uint32 SoundType = 0;    // retail SoundType the play resolved from (0 = a DID passed directly);
		                         // drives the Modern concurrency class (#1498)
		bool   bWorldIndependent = false;   // a UE-owned unplaced voice that may sound out of world (the logout
		                                    // tunnel's portal-space loop, #7338); ring events never set it
		bool   bAwaitedEmitter = false;     // already held once for its emitter (AwaitingEmitter)
	};
	/** Voices whose emitter this tick's native frame does not hold yet, retried once on the next tick (#9457). */
	TArray<FAcSoundVoice> AwaitingEmitter;
	uint32 AwaitingEmitterEpoch = 0; // the session they were drained from; one tick's drain, so one epoch
	void RetryAwaitingEmitter(const FAcFrameContextV2& Ctx);
	void DiscardAwaitingEmitter();
	TArray<FAcSoundVoice> RetainBuffer; // held only in Pending; split + cleared at the arm token
	// The retention is bounded: the drain fires every render tick and the pending window is a few
	// frames, so this is generous. Exceeding it means the producer outran the handoff -> fail + retry.
	static constexpr int32 kRetainCap = 512;

	// PR-C render counters (cumulative; not reflected, not persisted).
	uint64 VoicesRendered = 0;     // voices ACCEPTED for playback (synchronously active or completed); see the
	                               // ESpawnResult "Played" note re: a later async audio-thread reject
	uint64 VoicesCenter = 0;
	uint64 VoicesClientResolved = 0;
	uint64 EmitterLost = 0;
	// Last loss-counter total warned about, for the default-visible loss Warning. A member
	// (not a function-static) so it resets with the counters when a new world rebuilds this domain.
	uint64 PrevAudioLossWarnedTotal = 0;
	uint64 ModeScopedDiscarded = 0;
	uint64 PreCutoverDiscarded = 0;
	uint64 OutOfWorldDropped = 0;  // owned events (ordinal >= baseline) drained while out-of-world: cannot be
	                               // placed (no world/listener/mirror), so counted-and-dropped, never silent
	uint64 RetainDiscarded = 0;    // retained (pending / deferred-arm) events dropped by a reset or reload
	                               // before they could be rendered -- counted so a reload mid-Pending is not
	                               // a silent loss (auditable; a Faithful window recording any is disqualified)
	uint64 DeviceDropped = 0;      // a resolved voice that could not be spawned (audio device disabled, playback
	                               // disallowed, or FAudioDevice::CreateComponent declined) -- not "rendered"
	uint64 PolicyDropped = 0;      // PR-D: an incoming voice CULLED by the per-bus concurrency cap (it never
	                               // played). A POLICY drop (ADR loss taxonomy): reported separately, NOT loss.
	uint64 PolicyEvicted = 0;      // PR-D: an already-accepted voice STOPPED early to admit a stronger incoming
	                               // one it strictly outranks (lower class, then not player focus, then lower
	                               // priority; the quietest such voice is chosen). Lifecycle metric; the stopped voice had
	                               // already counted as accepted (rendered), so this is observability, not a terminal category.
	uint64 LateEvents = 0;
	uint64 HandoffFailures = 0;
	uint64 MaxConsumerAgeFrames = 0;   // producer-to-UE-consumer age high-water (feeds the P5 late bound)
	uint64 OriginalViewRendered = 0;   // complete dispatch stream accepted on the dedicated Faithful route
	uint64 BoundaryDropped = 0;        // late event predating the presentation generation stamped at consumption
	bool bCertificationWindowActive = false;
	uint64 CertificationAgeSamples = 0;
	uint64 CertificationMaxConsumerAgeFrames = 0;
	uint64 CertificationBoundaryStimuli = 0;
	uint64 CertificationBoundaryDropped = 0;
	uint64 CertificationBoundaryEscaped = 0;

	// Engage/render helpers (all defined in the .cpp, which includes the protocol header).
	void DriveOwnership(const struct FAcAudioControlState& Control, const FAcFrameContextV2& Ctx, double Now);
	void DriveNativeOwnership(const FAcFrameContextV2& Ctx);
	bool IssueModeRequest(const struct FAcAudioControlState& Control, uint32 DesiredMode,
		double Now, const TCHAR* Why);
	void LatchBaseline(const struct FAcAudioControlState& Control);
	void FlushRetained(const FAcFrameContextV2& Ctx);
	void DiscardRetained(const TCHAR* Why); // count (RetainDiscarded) + clear retained events dropped unrendered
	// Drop baseline/pending, keep the session latch.
	void ResetOwnershipKeepLatch(const TCHAR* Why, bool bKeepInterfaceSounds = false);

	// TickDomain phase helpers, in tick order (AcAudioDomain.cpp; the ResolveTest hook and the cookless
	// registry prewarm retry live with the resolver in AcAudioDomainRegistry.cpp).
	void TickDirectEndpointCleanup();  // P5F: silence every UE-owned voice once the direct endpoint is reached
	void TickResolveTestHook();        // ac.audio.ResolveTest edge-detected test resolve
	void TickListenerAndEnvironment(const FAcFrameContextV2& Ctx, float Dt); // listener pose, reverb, occlusion
	void TickPlayerFocus(const FAcFrameContextV2& Ctx); // cache the player's current target (#1498)
	void TickCooklessRegistryPrewarm(double Now, bool bReaderConnected); // deferred cookless registry prewarm + fail-closed deadline
	void RecordAudioControlSnapshot(const FAcAudioControlState& Control); // change-gated log + cache the control read
	void AccumulateRingLossCounters(const FAcSoundRingStats& Stats);      // fold the ring's cumulative loss counters
	void ConsumeDrainedEvents(const TArray<AcSoundEvent>& Events, const FAcSoundRingStats& Stats,
		uint32 Count, const FAcAudioControlState& Control, const FAcFrameContextV2& Ctx, double Now);
	void UpdateCertifiedReadiness(const FAcAudioControlState& Control, bool bControlValid,
		const FAcFrameContextV2& Ctx);
	void LogThrottledAudioStatus(double Now); // 5 s Verbose status dump + loss-counter Warning

	// The terminal fate of one owned event through RenderVoice, so a diagnostic can pin exactly where a
	// dispatch went (issue #1472: the first war-magic cast after a fresh REPLAY arm is silent). Every
	// path RenderVoice can take ends in exactly one of these; the enum encodes the routing branch AND its
	// spawn outcome so "rendered but inaudible" is distinguishable from each discard/drop cause.
	enum class EVoiceDisposition : uint8
	{
		OutOfWorld,            // no world/listener -- counted OutOfWorldDropped
		ModeScoped,            // ambient/interface under a Remastered scope -- ModeScopedDiscarded
		BoundaryDrop,          // predates the presentation cutover -- BoundaryDropped
		ZeroDid,               // backstop dispatch, no Wave DID
		Unresolved,            // Wave DID not resident (async-loading / unresolvable)
		OriginalViewPlayed, OriginalViewDeviceDeclined, OriginalViewPolicyCulled,
		FaithfulPlayed, FaithfulDeviceDeclined, FaithfulPolicyCulled,
		CenterPlayed, CenterDeviceDeclined, CenterPolicyCulled,
		ClientResolvedPlayed, ClientResolvedDeviceDeclined, ClientResolvedPolicyCulled,
		AwaitingEmitter,       // not terminal: the sound is newer than this tick's native frame; held for the next one
		EmitterLost,           // no mirror or valid published position -- never placed at the listener
		MirroredPlayed, MirroredDeviceDeclined, MirroredPolicyCulled,
		PublishedPlayed,       // actor pending; placed using this tick's coherent object publication
	};
	static const TCHAR* VoiceDispositionName(EVoiceDisposition Disposition);
	// Route one owned event to a bus, record it in VoiceHistory and return its terminal disposition.
	EVoiceDisposition RenderVoiceInternal(const FAcSoundVoice& Voice, const FAcFrameContextV2& Ctx);
	// The classify+spawn body of RenderVoiceInternal.
	EVoiceDisposition RouteVoice(const FAcSoundVoice& Voice, const FAcFrameContextV2& Ctx);
	// Append one rendered voice (a routed event or a native interface cue) to VoiceHistory.
	void RecordVoice(const FAcSoundVoice& Voice, EVoiceDisposition Disposition);
	struct FAcVoiceHistoryEvent
	{
		uint64 Sequence = 0;
		int64 TimeMilliseconds = 0; // Unix time, the clock the motion trace stamps with
		uint32 SoundId = 0;
		uint32 ObjectId = 0;
		uint32 Flags = 0;
		uint32 SoundType = 0;
		EVoiceDisposition Disposition = EVoiceDisposition::OutOfWorld;
	};
	TAcDiagnosticHistory<FAcVoiceHistoryEvent, 1024> VoiceHistory;
	EVoiceDisposition RenderOriginalViewVoice(UWorld& World, USoundWave& Wave, const FAcSoundVoice& Voice);
	// Render one owned event, then (when ac.audio.TraceCast != 0 and the event is a world dispatch --
	// not ambient/interface) log its identity + disposition on one line, so a war-magic cast is isolated
	// deterministically past the ambient-saturated ring (issue #1472).
	void RenderVoice(const FAcSoundVoice& Voice, const FAcFrameContextV2& Ctx);
	// #8949: one rate-limited Warning per failure class for a requested sound that did not play (or played muted).
	FAcAudioDropWarning DropWarnings[static_cast<int32>(EAcAudioDropClass::Count)];
	void WarnDroppedSound(EAcAudioDropClass Class, const FString& Detail);
	void WarnIfVoiceDropped(const FAcSoundVoice& Voice, EVoiceDisposition Disposition);
	FString DescribeNativeArmBlock(const FAcFrameContextV2& Ctx) const;

	// The outcome of a spawn attempt, so RenderVoice can account each event in exactly one terminal
	// category: Played -> rendered (accept-granularity, see NOTE), DeviceDeclined -> DeviceDropped,
	// PolicyCulled -> PolicyDropped.
	// NOTE on "Played": a per-tick concurrency cap must decide admission/eviction SYNCHRONOUSLY (bounding
	// the burst this frame is the whole point), so Played means "ACCEPTED FOR PLAYBACK" -- the outcome
	// knowable when Play() returns: either synchronously active, or synchronously completed (editor
	// game-thread audio, confirmed via OnAudioFinishedNative). When Unreal uses a separate audio thread it
	// can still reject an accepted sound LATER (ReportSoundFailedToStart -> PlaybackCompleted(bFailedToStart)).
	// That case is self-healing rather than mis-bounding: the rejected voice stops, so PruneBus reclaims its
	// slot on the next admission to that bus and the cap stays correct -- only the `rendered` DIAGNOSTIC
	// counter is at accept granularity (it slightly over-counts a late async reject). We deliberately do not
	// defer admission to await the async result; that would break the synchronous per-tick bound.
	enum class ESpawnResult : uint8 { Played, DeviceDeclined, PolicyCulled };

	// How a Modern bus voice is mixed (ADR 0025 sec 8).
	enum class EBusVoiceMix : uint8
	{
		Flat,           // 2D at VolumeMultiplier (native interface cues, FROM_CENTER world sounds)
		Attenuated,     // at Location, VolumeMultiplier under Modern distance attenuation (P4 ambience)
		ClientLevel,    // at Location for direction/reverb, VolumeMultiplier carries the client's resolved
		                // level (authored volume x distance x indoor), so no Unreal distance falloff (#1498)
		ClientResolved, // the client's own pan + gain; missing-emitter fallback, no trustworthy position
	};
	ESpawnResult SpawnBusVoice(class UWorld* World, USoundWave* Wave, USoundClass* Bus, FName BusName,
		EBusVoiceMix Mix, const FVector& Location, float Priority, float VolumeMultiplier,
		bool bIsUiSound = false, int32 ClientPan = 0, bool bIs3D = false, uint32 SoundId = 0,
		EAcVoiceClass Class = EAcVoiceClass::Normal, bool bPlayerFocus = false,
		UAudioComponent** OutComponent = nullptr); // the voice, when it is playing and tracked

	// --- PR-D: Modern per-bus voice concurrency (bounded-cost; ADR sec 4 / voice budget) ---
	// Each spawned voice is tracked under its bus so a burst (a crowded town, a dungeon pull) stays
	// bounded per bus. At the cap a new voice is admitted ONLY by evicting an active voice it strictly
	// outranks -- by class, then player focus, then ring_priority (retail's rule: equal denies) --
	// so an equal newcomer never cuts an incumbent off; otherwise the incoming voice is culled. The victim
	// is the weakest by rank, then the quietest at spawn. Both outcomes are POLICY drops (never
	// transport/reader loss).
	struct FAcActiveVoice
	{
		TWeakObjectPtr<class UAudioComponent> Comp;
		float   Priority = 0.0f;   // ring_priority
		float   Level = 0.0f;      // linear volume multiplier at spawn (victim tie-break; occlusion base)
		EAcVoiceClass Class = EAcVoiceClass::Normal; // from the retail SoundType (#1498)
		uint32  SoundId = 0;       // Wave DID, for targeted stop-by-DID (issue #1502)
		bool    bPlayerFocus = false; // emitted by the local player or their current target (#1498)
		bool    bOccludable = false;  // a placed Modern voice whose level/tone follow occlusion (#1567)
		float   Occlusion = 0.0f;     // smoothed 0 (clear line to the listener) .. 1 (fully occluded)
	};
	TMap<FName, TArray<FAcActiveVoice>> BusVoices;

	// Drop finished/destroyed voices (bAutoDestroy reaps one-shots -> the weak ref goes stale) from a
	// bus list before a concurrency decision, so the count reflects only voices still audible.
	void PruneBus(TArray<FAcActiveVoice>& Voices);
	// Stop + drop every currently-tracked voice (Modern per-bus AND Faithful ring) whose Wave DID matches,
	// so a UE-owned re-emission can be cut precisely instead of playing out its one-shot. Used to end the
	// portal-space loop fill the instant the gate stops holding the tunnel, so it does not bleed into the
	// collapse/reveal (issue #1502).
	void StopVoicesByDid(uint32 Did);
	// Stop + drop EVERY voice this domain spawned (Modern per-bus + Faithful ring) and reset both
	// trackings. Called only on a GENUINE reset (real teardown / epoch reload), never on an ordinary
	// connected out-of-world transition -- our voices set bStopWhenOwnerDestroyed=false and are
	// world-registered, so without this a reload would bleed the prior session's audio into the next and
	// leave stale occupancy that lets the caps be transiently exceeded (rv-15572-6 #1).
	// bKeepInterfaceSounds: the interface's belong to no session, and one may be the way into the next.
	void StopAllOwnedVoices(bool bKeepInterfaceSounds = false);
	// Lets the interface's sounding voices be heard in Original View to their end.
	void SendInterfaceVoicesToOriginalView();
	// The current Mattekar listener (camera) world pose, for voice placement and the Faithful /
	// client-resolved pan frame. False (out params untouched) if unavailable (out of world / no camera).
	bool GetListenerPose(const FAcFrameContextV2& Ctx, FVector& OutLoc, FRotator& OutRot) const;

	// --- P4: region-profile ambience against Mattekar's loaded geometry. ---
	FAcAmbientScheduler AmbientScheduler;
	bool bAmbientRuntimeActive = false;
	bool bAmbientPrewarmRequested = false;
	bool bAmbientPrewarmFailed = false;
	uint64 AmbientDecisions = 0;
	uint64 AmbientRendered = 0;
	uint64 AmbientResolveDeferred = 0;
	uint64 AmbientTerrainUnavailable = 0;
	uint64 AmbientProfileUnavailable = 0;
	uint64 AmbientPlacementHits = 0;
	uint64 AmbientPlacementFallbacks = 0;
	void PrewarmAmbientWaves();
	void UpdateAmbientAudio(const FAcFrameContextV2& Ctx, double NowSeconds);
	void StopAmbientAudio();
	// Native owns the tunnel loop, the logout tunnel's too (Reader may then be disconnected or null).
	// Retail-backed playback only fills the tail past the stock dispatches.
	void UpdatePortalSpaceAudio(const FAcFrameContextV2& Ctx, const FAcBridgeReader* Reader, double NowSeconds);
	void StopPortalSpaceAudio();
	double PortalFillLastSeconds = 0.0; // time of the last portal-fill emission; 0 while the fill is idle
	bool   bPortalFillActive = false;   // a fill voice is (re)emitting; on its falling edge cut the voice
	void UpdateNativeOriginalViewRainAudio(const FAcFrameContextV2& Ctx, bool bNative, double NowSeconds);
	void StopNativeOriginalViewRainAudio();
	double NativeRainNextSeconds = 0.0;
	bool FindAmbientLocation(const FAcFrameContextV2& Ctx, const FAcAmbientPlayDecision& Decision,
		FVector& OutLocation);

	// --- P4: native interface catalog. ---
	bool bInterfacePrewarmFailed = false;
	uint64 InterfaceRendered = 0;
	uint64 InterfaceRejected = 0;
	UFUNCTION() void HandleInterfaceButtonPressed();
	UFUNCTION() void HandleInterfaceSliderReleased();
	void BindInterfaceControl(UWidget& Control);
	void PrewarmInterfaceWaves();
	void FlushDeferredInterfaceSounds();
	/** On the first tick in the world: a click made before it is not heard inside, the portal's opening is (#9476). */
	void DropPreWorldInterfaceSounds(bool bInWorld);
	bool bInterfaceWasInWorld = false;
	bool AreRequiredAssetsReady() const;
	bool IsAudioOutputUsable(const FAcFrameContextV2& Ctx) const;
	TArray<EAcInterfaceSoundCue> DeferredInterfaceCues;
	/** The native backend has no client to take the sound over from, so interface cues wait for no ownership: in the
	 *  world, and before it on the new character screens (#9476). */
	bool bNativeInterface = false;

	// --- PR-E: Faithful model (ADR sec 8) ---
	// True when the durable fidelity setting selects Faithful, unless ac.audio.Faithful explicitly
	// overrides it. This is live-tunable (unlike the one-way ownership latch) and read per spawn.
	bool IsFaithful() const;
	// #1570: Modern headphones (HRTF) mode -- the durable player setting unless ac.audio.Headphones3D
	// forces it (-1 = setting, 0 = off, 1 = on). Read per spawn; voices already playing keep their mode.
	bool IsHeadphones3D() const;
	// The Remastered gain that turns a loud retail wave down toward the corpus level: the durable Even Out Loud
	// Sounds setting unless ac.audio.NormalizeEffects forces it (-1 = setting, 0 = off, 1 = on). Unity when it is
	// off or the wave was never measured. Original View never calls it.
	float FindRemasteredLoudnessTrim(uint32 Did) const;
	// Faithful spawn: dry presentation (client_pan/client_gain applied directly, no Modern spatialization/
	// attenuation/occlusion), admitted through the section-8 rotating-cursor ring (retail voice set). Same
	// ESpawnResult accounting as SpawnBusVoice (Played/DeviceDeclined/PolicyCulled). CategoryVolume scales the
	// client's gain: an Original View voice's World, Ambience or Interface volume (#5954).
	ESpawnResult SpawnFaithfulVoice(class UWorld* World, USoundWave* Wave, USoundClass* Bus,
		float RingPriority, int32 ClientPan, int32 ClientGain, bool bIs3D, uint32 SoundId = 0,
		float CategoryVolume = 1.0f);
	// The single UE-side 16-slot ring reconstructing the retail funnel's arbitration for the Faithful path
	// (World bus only in Remastered; ambient/interface are discarded). Reset on reload / real teardown.
	FAcFaithfulVoiceRing FaithfulRing;
	uint64 FaithfulRendered = 0;   // voices accepted through the sec-8 ring (Faithful path); diagnostics
	uint64 FaithfulDenied = 0;     // ring DENIED the play (all slots equal-or-higher priority) -> a policy drop

	// --- PR-F: weather audio (ADR 0015 -> Weather bus). Mattekar RENDERS weather sound; the weather domain
	// keeps authoring the STATE (rain seam + shelter) and SCHEDULING thunder. The rendering -- the looping
	// rain bed + the scheduled thunder one-shots + their state -- is owned by UAcWeatherAudioRenderer
	// (an owned UObject sub-service); these stay thin null-safe delegators so TickDomain / Deinitialize /
	// OnBridgeLost are untouched. Independent of the client-sound REPLAY ownership. ---
	UPROPERTY(Transient) TObjectPtr<UAcWeatherAudioRenderer> WeatherAudioRenderer;
	void UpdateWeatherAudio(const FAcFrameContextV2& Ctx); // drive rain + drain/schedule/render thunder each tick
	void StopWeatherAudio();                               // stop the rain rig + clear pending + stop thunder (out-of-world/reset)

	// --- The Sho gate's wind-rung bells (#3452) on the World bus, owned by UAcShoGateBellAudio: placed
	// strikes from the same swing the gate's material draws. Audible on the same owner gate as weather. ---
	UPROPERTY(Transient) TObjectPtr<UAcShoGateBellAudio> ShoGateBellAudio;
	UPROPERTY(Transient) TObjectPtr<UAcSurfAudio> SurfAudio = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcFreshwaterAudio> FreshwaterAudio = nullptr;

	// Player motion through water on the World bus, independent of shoreline ambience.
	UPROPERTY(Transient) TObjectPtr<UAcWadingAudio> WadingAudio = nullptr;
	// Seasonal footsteps on the World bus, and a winter bed that owns the ambience on Winter
	// ground (the region's terrain ambience is mode-scoped away while it plays, except a settlement's own sounds).
	UPROPERTY(Transient) TObjectPtr<UAcWinterAudio> WinterAudio = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSpringDawnAudio> SpringDawnAudio = nullptr;
	TWeakObjectPtr<UAudioComponent> CricketVoice;
	float CricketPauseSeconds = 1.0f;
	void UpdateCrickets(UWorld& World, float Activity);
	void StopCrickets();
	bool bWinterBedOwnsAmbience = false;
	void UpdateSeasonAudio(const FAcFrameContextV2& Ctx, const AcWindGust::FState& Wind, const FAcFootfall& Footfall);
	void UpdateExteriorAudio(const FAcFrameContextV2& Ctx);
	void StopExteriorAudio();

	// --- DID -> USoundWave async resolver (PR-B) ---
	// The generated registry (committed, /Game/Mattekar/Audio), loaded once at Initialize.
	UPROPERTY(Transient) TObjectPtr<UAcSoundRegistry> SoundRegistry;
	FStreamableManager Streamable;       // owns the async load handles; freed with the domain
	UPROPERTY(Transient) TMap<int32, TObjectPtr<USoundWave>> PrewarmedWaves; // strong refs for the complete registry
	TMap<int32, FString> WaveCandidateIdentities;
	TMap<int32, uint64> WaveCatalogEpochs;
	TMap<int32, TSet<FString>> FailedWaveCandidates;
	uint64 FailedWaveCandidateCatalogEpoch = 0;
	TSharedPtr<FStreamableHandle> CommittedRenditionWaveHandle;
	TSet<int32> PendingLoads;            // DIDs with an in-flight async request (de-dupe)
	struct FPendingWaveLoad
	{
		FSoftObjectPath Path;
		FString CandidateIdentity;
		uint64 CatalogEpoch = 0;
		bool bCatalogCandidate = false;
	};
	TMap<int32, FPendingWaveLoad> PendingWavePlans;
	TSet<int32> MissingDids;             // DIDs whose soft ref resolved to nothing (stop retrying)
	bool bRegistryPrewarmRequested = false;
	bool bRegistryPrewarmFailed = false;
	// Cookless (Local-set) only: deadline for the deferred registry prewarm retry (TickDomain). The
	// runtime sound route is not plannable until the rendition subsystem publishes its capability/
	// catalog after this domain's Initialize, so the boot prewarm cannot fill the registry; the tick
	// retries until the route is ready, and fails closed (loud) if it never becomes ready by this time.
	// 0.0 = unset; lazily set to Now + budget on the first eligible tick with the reader connected.
	double RuntimeRegistryPrewarmDeadlineSeconds = 0.0;
	// Cookless only: the registry entry the sliced prewarm resumes at next tick (#8327).
	int32 RuntimeRegistryPrewarmCursor = 0;
	// Cookless only (#8949): the registry entry that probes the runtime route. It moves on when the probe wave is
	// absent from the player's archive, so one missing wave cannot hold the whole prewarm back until the deadline.
	int32 RuntimeRegistryProbeIndex = 0;
	uint64 SoundsResolved = 0;          // returned a resident wave
	uint64 SoundsPending = 0;            // async load kicked / in flight (voice dropped this frame)
	uint64 SoundsMissing = 0;            // not in the registry, or permanently unresolvable
	int32  LastResolveTestDid = 0;       // ac.audio.ResolveTest edge-detect (fire once per new value)

	void LoadRegistry();                 // LoadObject the committed registry asset (Initialize)
	void PrewarmRegistryWaves();         // make all 786 waves resident before REPLAY ownership can arm
	void OnSoundLoaded(int32 Did);       // async completion: clear pending / latch permanently-missing

	// --- ADR 0033 P3 runtime-sound route (build a UAcRuntimeSoundWave from an ACWV archive
	// instead of loading a cooked Classic USoundWave). Opened before the
	// rendition participant registers so the participant advertises RuntimeContentCacheV1 (captured
	// once at registration) only when the archive is ready. ---
	void ConfigureRuntimeSoundArchive();
	// Attempt the runtime route for one wave DID: plan via ResolveRuntimeWave, and on a selected
	// RuntimeArchive route (within budget) decode + build the wave. Returns null on any typed retreat
	// (participant/eligibility/budget/construction/archive), leaving OutResolution.RepresentationReason
	// set for diagnostics. Classic playback remains pending/null; only explicitly selected authored
	// providers may use cooked assets. Mirrors the skeletal consumer's typed retreat accounting.
	UAcRuntimeSoundWave* ResolveRuntimeWaveArchive(
		uint32 Did, EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution);
	// Ensure the runtime source wave for a DID served by the ACWV archive is resident in
	// RuntimeResidentWaves, building it once via ResolveRuntimeWaveArchive. This is the SHARED runtime
	// route for both the live ResolveSound playback path and the rendition participant's Prepare
	// staging, so a cookless build renders and STAGES the same rendition-independent UAcRuntimeSoundWave
	// rather than a cooked SoundWave uasset that does not exist on disk. Unlike ResolveSound it never
	// early-outs on an active rendition transition (the participant stages mid-transaction). Returns the
	// resident runtime wave, or null when the DID is not runtime-served this session (policy routed it
	// to cooked, or a typed retreat), which the caller falls through to the cooked registry path.
	USoundWave* EnsureRuntimeWaveResident(uint32 Did);
	void RecordFailedRuntimeWaveRoute(int32 Did, const FString& RouteId, uint8 Reason);
	// Distinct registry DIDs resident as a cooked (PrewarmedWaves) OR runtime (RuntimeResidentWaves)
	// wave. The ownership-readiness count must include runtime residency, else a runtime DID leaves
	// the registry gate short and REPLAY ownership never arms.
	int32 CountResidentRegistryWaves() const;

	// Runtime waves live in their OWN resident map, deliberately separate from PrewarmedWaves: the
	// rendition participant's Commit swaps PrewarmedWaves wholesale with the staged cooked set on a
	// Classic/Restored/Remastered transition, which must NOT evict a runtime wave (the retail source
	// PCM is rendition-independent) and re-consume its budget. Strong refs, so a runtime wave built
	// once survives GC and every transition; keyed by DID (stable for the configured archive).
	UPROPERTY(Transient) TMap<int32, TObjectPtr<USoundWave>> RuntimeResidentWaves;
	// Each runtime retail wave's loud-part level (AcAudioLoudness), measured once when the wave is built and
	// kept beside RuntimeResidentWaves. A wave with no entry (a cooked wave) plays untrimmed.
	TMap<int32, float> RetailWaveActiveLevelDb;

	// The configured ACWV archive + its representative-route provenance (installed-set when an
	// accepted Local set lists it, else self-contained from the archive hash). Reason stored as the
	// enum's uint8 to keep the header free of the planning header.
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> RuntimeSoundArchive;
	TArray<uint8> RuntimeSoundArchivePackContentId;
	TArray<uint8> RuntimeSoundArchiveSha256;
	FString RuntimeSoundArchiveRelativePath;
	uint64 RuntimeSoundArchiveBytes = 0;
	uint64 RuntimeSoundBudgetBytes = MAX_uint64;     // -AcRuntimeContentBudgetBytes (default unlimited)
	uint64 RuntimeSoundBudgetRemaining = MAX_uint64; // consumed as runtime waves are built
	bool bRuntimeSoundReady = false;
	bool bRuntimeSoundProvenanceLocalSet = false;
	// True only for a COOKLESS (zero-container) accepted Local set -- EMattekarLocalBootstrapState::
	// AcceptedCookless. This flag gates the deferred registry prewarm in TickDomain.
	bool bRuntimeSoundCookless = false;
	uint64 RuntimeWavesBuilt = 0;
	uint64 RuntimeWavesRetreated = 0;
	struct FAcFailedRuntimeWaveRoute { FString RouteId; uint8 Reason = 0; };
	TMap<int32, FAcFailedRuntimeWaveRoute> FailedRuntimeWaveRoutes;
#if WITH_DEV_AUTOMATION_TESTS
public:
	/** Harness-only: drive the runtime-sound resolver + live ResolveSound path for one DID and
	 *  report the plan reason, the built runtime wave, whether the live path returned a runtime wave,
	 *  and whether the single runtime route terminated missing. */
	bool ResolveRuntimeSoundForProof(
		uint32 Did, FMattekarRenditionAssetResolution& OutResolution,
		bool& bOutRuntimeBuilt, bool& bOutLiveRuntime, bool& bOutLiveMissing);
	bool IsRuntimeSoundProvenanceLocalSet() const { return bRuntimeSoundProvenanceLocalSet; }
	void ForcePresentationEndpointForTesting(EAcAudioPresentation Target)
	{
		PresentationPolicy.ForceEndpoint(Target);
	}
	void LoadBusGraphForTesting() { LoadBusGraph(); }
private:
#endif

	// --- authored bus graph (PR-B) ---
	// The child buses (World/Ambience/Weather/Interface/Music/OriginalView) + their submixes, loaded
	// + held resident at Initialize so the sound-class hierarchy (parented under the ADR 0021
	// Mattekar Effects class) and the submix graph are live and registered for PR-C routing. The
	// Effects PARENT itself stays owned by MattekarSettingsSubsystem (its durable volume control).
	UPROPERTY(Transient) TMap<FName, TObjectPtr<USoundClass>> BusClasses;
	UPROPERTY(Transient) TMap<FName, TObjectPtr<USoundSubmix>> BusSubmixes;
	UPROPERTY(Transient) TObjectPtr<USoundSubmix> EffectsSubmix;

	// --- #1567: Modern spatial extras (reverb send bus, occlusion, distance low-pass). ---
	// SMX_AcWorldReverb is a send-only child of Effects (null when the committed graph predates it --
	// reverb is then off, nothing else changes). Its reverb effect is a runtime preset bound per world
	// through a chain override; settings follow the listener's environment.
	UPROPERTY(Transient) TObjectPtr<USoundSubmix> WorldReverbSubmix;
	UPROPERTY(Transient) TObjectPtr<USubmixEffectReverbPreset> WorldReverbPreset;
	// #1570: Resonance's configured binaural output. Headphones mode engages only when it exists under
	// Effects; otherwise Resonance would fall back to a stub submix wired to master, bypassing Effects.
	bool bBinauralRouteValid = false;
	TWeakObjectPtr<UWorld> ReverbBoundWorld;
	Audio::FDeviceId ReverbBoundDeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE); // the device the chain override is on
	EAcReverbEnvironment ReverbEnvironment = EAcReverbEnvironment::Outdoor;
	float AppliedReverbWet = -1.0f;   // last settings pushed to the preset (-1 = none yet)
	float AppliedReverbDecay = -1.0f;
	void UpdateReverbEnvironment(const FAcFrameContextV2& Ctx);
	void ReleaseReverbBinding();
	// Configure a freshly created placed Modern voice (Attenuated or ClientLevel): distance low-pass on
	// its attenuation, the reverb send, and its starting occlusion. Returns that occlusion (0..1).
	float ConfigureModernSpatialVoice(UWorld& World, UAudioComponent& Comp, const FVector& Location, float Level);
	// Re-trace and smooth every tracked occludable voice once per tick.
	void UpdateVoiceOcclusion(UWorld& World, float DeltaSeconds);
	// 0 = clear line from the listener to Location, 1 = an opaque wall between (filtered walk past
	// EnvCell portal faces, like the follow camera). 0 when occlusion is disabled or there is no world.
	// Adds the line traces it issued to InOutTraces (the #1577 cost counter).
	float TraceOcclusion(UWorld& World, const FVector& Location, int32& InOutTraces) const;
	static void ApplyOcclusion(UAudioComponent& Comp, float Level, float Occlusion);

	// --- P5A: generation-tagged Original View routing + root-bus crossfade. ---
	FAcAudioPresentationPolicy PresentationPolicy;
	class FAudioCommandFence* PresentationPrepareFence = nullptr;
	uint32 PresentationPrepareFenceGeneration = 0u;
	uint64 PresentationCutoverFrame = 0u;
	uint32 PresentationCutoverEpoch = 0u;
	float LastAppliedRemasteredGain = -1.0f;
	float LastAppliedOriginalViewGain = -1.0f;
	Audio::FDeviceId LastAppliedGainDeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE); // where those gains went
	// Retail's Sound.PlaySoundOnlyWhenActive: while Original View owns the audio, False keeps sound playing with the
	// window in the background (the engine mutes it there by default); leaving Original View restores the engine's value.
	FAcRetailPreferenceReader PlaySoundPreferences;
	bool bPlaySoundOnlyWhenActive = true;
	bool bUnfocusedVolumeOverridden = false;
	float SavedUnfocusedVolume = 0.0f;
	void ApplyUnfocusedVolume();
	void RestoreUnfocusedVolume();
	void UpdatePresentationMix(float DeltaSeconds);
	bool ApplyPresentationGains(bool bForce = false);
	void FinishPresentationPrepare(bool bWait);
	void ForceRemasteredEndpoint();

	void LoadBusGraph();                 // LoadObject the committed bus assets (Initialize)
	void UpdateListener(const FAcFrameContextV2& Ctx); // point the AudioListener at the Mattekar camera
	void ClearListener();                // release the AudioListener override (camera gone / teardown)
	TWeakObjectPtr<APlayerController> ListenerPC; // the PC the override is set on
	bool bListenerOverrideActive = false;
	FVector ListenerLocation = FVector::ZeroVector; // Mattekar camera position, cached each tick (ZeroVector if none)
	bool bHaveListenerPose = false; // this tick's GetListenerPose succeeded (the origin is a valid pose)
	uint32 SelectionLastSeq = 0u;   // ReadSelection change cursor
	uint32 PlayerTargetId = 0u;     // the player's current target (0 = none); its voices rank as player focus
	FRotator ListenerRotation = FRotator::ZeroRotator; // camera orientation, cached with the location so the
	                                                // PR-E Faithful pan can place a voice in the listener frame

	void ResetBaseline();
};
