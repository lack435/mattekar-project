#include "AcAudioDomain.h"
#include "AcAudioEnvironmentPolicy.h"
#include "AcFaithfulMix.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h" // FAcBridgeReader, FAcAudioControlState, ReadSoundEvents/ReadAudioControl
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"
#include "AcCameraDomain.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCharacterScreens.h"
#include "AcCore/AcMotionMessages.h"
#include "AcLobbyDomain.h"
#include "AcWeatherDomain.h"
#include "MattekarPlayerSettings.h"
#include "AcSurfaceResponseDomain.h"
#include "AcTeleportGate.h"
#include "AcSoundRegistry.h"
#include "AcWeatherAudioRenderer.h" // PR-F: owned weather-audio sub-service (rain bed + thunder rendering)
#include "AcShoGateBellAudio.h"     // #3452: the Sho gate bells
#include "AcSurfAudio.h"
#include "AcFreshwaterAudio.h"
#include "AcWadingAudio.h"
#include "AcWinterAudio.h"
#include "AcSpringDawnAudio.h"
#include "AcSpringPetalDomain.h"
#include "Util/AcWindGust.h"
#include "AcSeasonDomain.h"
#include "AcWaterDomain.h"
#include "AcAssetLibrary.h"
#include "AcRuntimeContentArchive.h" // ADR 0033 P3: FAcRuntimeContentArchive (sound record reader)
#include "AcRuntimeSound.h"          // ADR 0033 P3: FAcRuntimeSound::Decode + UAcRuntimeSoundWave
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "AcBridgeLog.h"
#include "Util/AcManifest.h"
#include "Util/AcRetailCameraMath.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

#include "Sound/SoundWave.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundAttenuation.h" // FSoundAttenuationSettings (per-voice Modern spatialization)
#include "Components/AudioComponent.h"
#include "Components/Button.h"
#include "Components/Slider.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "AudioDevice.h" // FAudioDevice::CreateComponent (configure SoundClassOverride before Play)
#include "AudioThread.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

#include "ac_bridge_protocol.h" // AcSoundEvent + AC_SOUND_* flags + AcAudioControlFlags (kept out of the UCLASS header)

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
	// Portal-space traversal loop (issue #1502), identified live from the bridge sound-event ring: the
	// client dispatches this DID from-center (object 0), priority 1.0, volume 0.3, gain -1000, bracketed
	// by the teleport enter/exit interface cues, and re-dispatches it only while IT is in portal space.
	// A slow load holds the gate's tunnel past that window, so the audio domain re-emits this DID to fill
	// the otherwise-silent tail.
	constexpr uint32 kPortalSpaceLoopDid = 0x0A000316u;
	// Fallback re-emit cadence used until the wave duration is resolvable (seconds). The live cadence is
	// the resolved wave's own duration, so each re-emit begins as the previous one ends.
	constexpr double kPortalFillFallbackCadenceSeconds = 1.75;
	constexpr uint32 kStormSkyRainDid = 0x0A00038Bu;
	constexpr double kStormSkyRainCadenceSeconds = 2.8;

	bool WantsNativeOriginalViewRain(bool bNativeOriginalView, bool bSkyExposed, const AcWeather& Weather)
	{
		constexpr uint32 RequiredFlags = AC_WEATHER_VALID | AC_WEATHER_ENABLED;
		return bNativeOriginalView && bSkyExposed && (Weather.flags & RequiredFlags) == RequiredFlags &&
			Weather.kind == AC_WEATHER_KIND_RAIN;
	}

	// Should a portal-loop fill be emitted this tick? True once the gate wants the tail filled and a full
	// cadence has elapsed since the last emission. LastSeconds <= 0 means idle, so the first filling tick
	// emits immediately -- no silent lead-in when the client's own loop has just stopped. Pure, so the
	// automation test can exercise the boundaries directly.
	bool ShouldEmitPortalFill(bool bGateWantsFill, double NowSeconds, double LastSeconds, double CadenceSeconds)
	{
		return bGateWantsFill && (LastSeconds <= 0.0 || (NowSeconds - LastSeconds) >= CadenceSeconds);
	}

	bool WantsPortalSpaceLoop(bool bHolding, bool bNative, const FAcTeleportState& Teleport)
	{
		return bHolding && (bNative || (Teleport.bClientModeValid && !Teleport.bClientInPortalSpace));
	}
	// P5: the STARTUP-LATCHED production audio-transaction switch (ADR 0025 principle 2).
	// Read ONCE at Initialize. When on, UAcAudioDomain starts in REPLAY and P5F may transfer ownership
	// to direct EMITTING only through Original View's generation-tagged transaction. When off, the client
	// keeps emitting and UE only drains-and-counts. The latch lives in the domain, so changing the CVar
	// after Initialize is inert:
	// P5 makes ownership the production default. Set 0 (ini [ConsoleVariables], command line, or
	// console before the world/PIE subsystem initializes) only for a development client-emitting run;
	// the value in force at domain Initialize is the session choice and later writes are inert.
	TAutoConsoleVariable<int32> CVarAudioSuppress(
		TEXT("ac.audio.Suppress"), 1,
		TEXT("ADR 0025 P5: take Mattekar audio ownership this session (default 1) -- suppress client audio "
		     "and render through UAcAudioDomain. Captured once at world init; 0 is a development opt-out."),
		ECVF_Default);

	// PR-E/PR-G: select the Faithful model (ADR sec 8). -1 consumes the durable player setting,
	// 0 forces Modern (spatialized emitter playback +
	// per-bus concurrency), 1 = Faithful (dry retail mix -- client_pan/client_gain applied directly, no
	// spatialization/attenuation/occlusion -- admitted through the 16-slot rotating-cursor ring that
	// reconstructs the retail funnel's voice set). Live-tunable (a presentation/arbitration choice, NOT the
	// one-way ownership latch): new voices follow the current value; in-flight voices finish under their own
	// model. Faithful is delivered implemented-but-uncertified in P3 (P5 certifies against the sec 7/8 gates).
	TAutoConsoleVariable<int32> CVarAudioFaithful(
		TEXT("ac.audio.Faithful"), -1,
		TEXT("ADR 0025 P3: audio model -- -1 uses the durable player setting, 0 forces Modern "
		     "(spatialized), 1 forces Faithful (dry retail mix via the section-8 rotating-cursor "
		     "voice ring). Live-tunable; implemented-but-uncertified in P3."),
		ECVF_Default);
}

void UAcAudioDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Backward-only: every dependency registers before the audio domain, so these resolve now.
	ObjectMirror = Owner.GetDomain<UAcObjectMirror>();
	Camera = Owner.GetDomain<UAcCameraDomain>();
	Weather = Owner.GetDomain<UAcWeatherDomain>();
	SurfaceResponse = Owner.GetDomain<UAcSurfaceResponseDomain>();
	Water = Owner.GetDomain<UAcWaterDomain>();
	Season = Owner.GetDomain<UAcSeasonDomain>();
	LeafSources = Owner.GetDomain<UAcSpringPetalDomain>();
	CharacterPresentation = Owner.GetDomain<UAcCharacterPresentationDomain>();
	WorldStreamer = Owner.GetDomain<UAcWorldStreamer>();
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	// PR-F: owned weather-audio renderer (rain bed + thunder). No dependencies of its own; driven each
	// tick and torn down in Deinitialize. NewObject<>(this) keeps it GC-rooted for the domain's lifetime.
	// Its recordings load in the background and are not part of AreRequiredAssetsReady.
	WeatherAudioRenderer = NewObject<UAcWeatherAudioRenderer>(this);
	WeatherAudioRenderer->BeginLoadSounds();
	ShoGateBellAudio = NewObject<UAcShoGateBellAudio>(this);
	ShoGateBellAudio->BeginLoadSounds();
	SurfAudio = NewObject<UAcSurfAudio>(this);
	FreshwaterAudio = NewObject<UAcFreshwaterAudio>(this);
	WadingAudio = NewObject<UAcWadingAudio>(this);
	WadingAudio->BeginLoad();
	WinterAudio = NewObject<UAcWinterAudio>(this);
	WinterAudio->BeginLoad();
	SpringDawnAudio = NewObject<UAcSpringDawnAudio>(this);
	LoadRegistry();
	// Open the runtime sound archive before registering so the participant advertises the runtime
	// service capability (captured once at registration) only when the archive is ready.
	ConfigureRuntimeSoundArchive();
	RegisterRenditionParticipant();
	LoadBusGraph();
	PrewarmInterfaceWaves();
	FString AmbientError;
	const FString AmbientPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("ambient_profiles.json"));
	if (AmbientScheduler.LoadFrozenFile(AmbientPath, AmbientError))
	{
		PrewarmAmbientWaves();
		UE_LOG(LogAcAudio, Log,
			TEXT("[audio] frozen ambient profiles loaded: stb=%d descriptors=%d terrain_bindings=%d waves=%d"),
			AmbientScheduler.GetStbSetCount(), AmbientScheduler.GetDescriptorCount(),
			AmbientScheduler.GetTerrainBindingCount(), AmbientScheduler.GetUniqueWaveCount());
	}
	else
	{
		UE_LOG(LogAcAudio, Warning, TEXT("[audio] P4 ambience disabled: %s"), *AmbientError);
	}
	// Capture the production transaction switch once. Original View changes mode through AcAudioRequest,
	// never by re-reading this CVar.
	bOwnershipLatched = CVarAudioSuppress.GetValueOnGameThread() != 0;
	if (bOwnershipLatched)
	{
		PrewarmRegistryWaves();
	}
	ResetBaseline();
	Ownership = bOwnershipLatched ? EOwnership::Idle : EOwnership::Off;
	ApplyPresentationGains(true);
	UE_LOG(LogAcAudio, Log, TEXT("[audio] ownership %s (ac.audio.Suppress=%d); bus graph %s, registry %s"),
		bOwnershipLatched ? TEXT("REQUESTED -- Mattekar will engage after required assets are ready")
		                  : TEXT("off -- client keeps emitting"),
		bOwnershipLatched ? 1 : 0, HasBusGraph() ? TEXT("loaded") : TEXT("MISSING"),
		HasRegistry() ? TEXT("loaded") : TEXT("MISSING"));
}

bool UAcAudioDomain::AreRequiredAssetsReady() const
{
	// The ownership switch is one-way for the session. Do not ask the bridge to suppress the client
	// until every presentation surface that replaces mode-scoped client audio is structurally usable
	// and the complete registry prewarm has completed successfully.
	if (!HasBusGraph() || SoundRegistry == nullptr || GetRegistryEntryCount() != 786 ||
		!bRegistryPrewarmRequested ||
		bRegistryPrewarmFailed || !AmbientScheduler.IsLoaded() ||
		!bAmbientPrewarmRequested || bAmbientPrewarmFailed || bInterfacePrewarmFailed ||
		!PendingLoads.IsEmpty() ||
		CountResidentRegistryWaves() != SoundRegistry->Waves.Num())
	{
		return false;
	}
	return true;
}

FString UAcAudioDomain::DescribeOwnershipReadiness() const
{
	return FString::Printf(
		TEXT("audio_assets=%d audio_graph=%d audio_registry=%d audio_registry_entries=%d ")
		TEXT("audio_registry_requested=%d audio_registry_failed=%d audio_ambient_loaded=%d ")
		TEXT("audio_ambient_requested=%d audio_ambient_failed=%d audio_interface_failed=%d ")
		TEXT("audio_pending_loads=%d audio_resident=%d audio_ownership=%s audio_control=%d ")
		TEXT("audio_control_epoch=%u audio_sound_epoch=%u audio_sound_seq=%u audio_baseline=%d ")
		TEXT("audio_render_epoch=%u audio_flags=%u audio_acked_mode=%u audio_acked_gen=%u ")
		TEXT("audio_owned_gen=%u audio_requested_mode=%u audio_expected_control_gen=%u audio_request_epoch=%u direct_desired=%d ")
		TEXT("audio_presentation=%s audio_presentation_gen=%u audio_gain_remastered=%.6f audio_gain_original=%.6f ")
		TEXT("audio_events_drained=%llu audio_voices_rendered=%llu audio_original_rendered=%llu ")
		TEXT("audio_transport_loss=%llu audio_backstop=%llu audio_nested=%llu audio_handoff_fail=%llu ")
		TEXT("audio_scoped_discarded=%llu audio_boundary_dropped=%llu audio_precut_discarded=%llu ")
		TEXT("audio_late=%llu audio_max_age_frames=%llu audio_policy_dropped=%llu audio_policy_evicted=%llu ")
		TEXT("audio_cert_age_samples=%llu audio_cert_max_age_frames=%llu ")
		TEXT("audio_cert_boundary_stimuli=%llu audio_cert_boundary_dropped=%llu audio_cert_boundary_escaped=%llu ")
		TEXT("audio_faithful_rendered=%llu audio_faithful_denied=%llu audio_faithful_ring=%d ")
		TEXT("audio_ambient_decisions=%llu audio_ambient_rendered=%llu audio_interface_rendered=%llu ")
		TEXT("audio_interface_rejected=%llu audio_world_active=%d audio_ambient_active=%d ")
		TEXT("audio_interface_active=%d audio_weather_rain=%d audio_thunder_rendered=%llu"),
		AreRequiredAssetsReady() ? 1 : 0, HasBusGraph() ? 1 : 0,
		SoundRegistry != nullptr ? 1 : 0, GetRegistryEntryCount(),
		bRegistryPrewarmRequested ? 1 : 0, bRegistryPrewarmFailed ? 1 : 0,
		AmbientScheduler.IsLoaded() ? 1 : 0, bAmbientPrewarmRequested ? 1 : 0,
		bAmbientPrewarmFailed ? 1 : 0, bInterfacePrewarmFailed ? 1 : 0,
		PendingLoads.Num(), CountResidentRegistryWaves(), GetOwnershipStateName(),
		bHaveControl ? 1 : 0, LastEpoch, SoundEpoch, SoundLastSeq,
		bHaveBaseline ? 1 : 0, RenderEpoch, LastFlags, LastAckedMode,
		LastAckedModeGen, OwnedModeGen, RequestedMode, RequestExpectedControlGen,
		RequestEpoch, bDirectEmissionDesired ? 1 : 0,
		PresentationPolicy.GetTarget() == EAcAudioPresentation::OriginalView
			? TEXT("original") : TEXT("remastered"),
		PresentationPolicy.GetCommittedGeneration(), PresentationPolicy.GetRemasteredGain(),
		PresentationPolicy.GetOriginalViewGain(), EventsDrained, VoicesRendered,
		OriginalViewRendered, TransportLoss, BackstopCount, NestedCount, HandoffFailures,
		ModeScopedDiscarded, BoundaryDropped, PreCutoverDiscarded, LateEvents,
		MaxConsumerAgeFrames, PolicyDropped, PolicyEvicted, CertificationAgeSamples,
		CertificationMaxConsumerAgeFrames, CertificationBoundaryStimuli,
		CertificationBoundaryDropped, CertificationBoundaryEscaped, FaithfulRendered,
		FaithfulDenied, GetFaithfulRingOccupied(), AmbientDecisions, AmbientRendered,
		InterfaceRendered, InterfaceRejected, GetActiveVoiceCount(FName(TEXT("World"))),
		GetActiveVoiceCount(FName(TEXT("Ambience"))),
		GetActiveVoiceCount(FName(TEXT("Interface"))),
		(WeatherAudioRenderer && WeatherAudioRenderer->IsRainPlaying()) ? 1 : 0,
		WeatherAudioRenderer ? WeatherAudioRenderer->GetThundersRendered() : 0);
}

void UAcAudioDomain::BeginCertificationWindow()
{
	bCertificationWindowActive = true;
	CertificationAgeSamples = 0;
	CertificationMaxConsumerAgeFrames = 0;
	CertificationBoundaryStimuli = 0;
	CertificationBoundaryDropped = 0;
	CertificationBoundaryEscaped = 0;
}

bool UAcAudioDomain::InjectCertificationBoundaryMatrix()
{
	UWorld* const World = GetWorld();
	const uint32 BoundaryCurrentEpoch = SoundEpoch == RenderEpoch ? RenderEpoch : 0u;
	if (!bCertificationWindowActive || World == nullptr ||
		Ownership != EOwnership::Active ||
		PresentationPolicy.GetTarget() != EAcAudioPresentation::OriginalView ||
		PresentationCutoverFrame <= 1u || PresentationCutoverEpoch == 0u ||
		PresentationCutoverEpoch != BoundaryCurrentEpoch)
	{
		return false;
	}

	const uint64 DroppedBefore = BoundaryDropped;
	const uint64 CertificationDroppedBefore = CertificationBoundaryDropped;
	const uint64 EscapedBefore = CertificationBoundaryEscaped;
	FAcFrameContextV2 Ctx;
	Ctx.World = World;
	Ctx.bInWorld = true;
	Ctx.BridgeEpoch = BoundaryCurrentEpoch;

	auto Drive = [this, &Ctx](uint32 Flags)
	{
		FAcSoundVoice Voice;
		Voice.FrameIndex = PresentationCutoverFrame - 1u;
		Voice.Flags = Flags;
		Voice.PresentationGeneration = PresentationPolicy.GetCommittedGeneration();
		Voice.bOriginalView = true;
		Voice.bCertificationBoundaryStimulus = true;
		++CertificationBoundaryStimuli;
		RenderVoice(Voice, Ctx);
	};
	Drive(AC_SOUND_AMBIENT);
	Drive(AC_SOUND_INTERFACE);

	return BoundaryDropped - DroppedBefore == 2u &&
		CertificationBoundaryDropped - CertificationDroppedBefore == 2u &&
		CertificationBoundaryEscaped == EscapedBefore;
}

bool UAcAudioDomain::IsAudioOutputUsable(const FAcFrameContextV2& Ctx) const
{
	if (Ctx.World == nullptr || GEngine == nullptr || !GEngine->UseSound() ||
		!Ctx.World->bAllowAudioPlayback || Ctx.World->IsNetMode(NM_DedicatedServer))
	{
		return false;
	}
	return Ctx.World->GetAudioDeviceRaw() != nullptr || GEngine->GetMainAudioDeviceRaw() != nullptr;
}

void UAcAudioDomain::Deinitialize()
{
	UnregisterRenditionParticipant();
	FinishPresentationPrepare(true);
	ForceRemasteredEndpoint();
	ClearListener(); // release the AudioListener override before we drop our references
	ReleaseReverbBinding(); // clear the per-world reverb chain override before the preset goes away
	// Stop + drop all owned voices (Modern per-bus + Faithful ring). The world's components auto-destroy
	// with the world, but stopping here is safe (stale weak refs resolve to null) and keeps teardown clean.
	StopAllOwnedVoices();
	if (WeatherAudioRenderer)
	{
		WeatherAudioRenderer->Reset(); // PR-F: silence the rain bed, drop scheduled thunder, destroy the rain voice
	}
	StopExteriorAudio();
	PrewarmedWaves.Reset();
	WaveCandidateIdentities.Reset();
	WaveCatalogEpochs.Reset();
	FailedWaveCandidates.Reset();
	FailedWaveCandidateCatalogEpoch = 0;
	PendingWavePlans.Reset();
	CommittedRenditionWaveHandle.Reset();
	Subsystem = nullptr;
	ObjectMirror = nullptr;
	Camera = nullptr;
	Weather = nullptr;
	SurfaceResponse = nullptr;
	Water = nullptr;
	LeafSources = nullptr;
	CharacterPresentation = nullptr;
	WorldStreamer = nullptr;
	Assets = nullptr;
	EffectsSubmix = nullptr;
}

void UAcAudioDomain::OnBridgeLost()
{
	// UAcBridgeSubsystem::Deinitialize calls DestroyAllMirrored after the reverse domain teardown,
	// which synchronously dispatches OnBridgeLost once more after this domain released its world and
	// bus graph. The domain teardown already forced the safe endpoint while those inputs were valid.
	if (Subsystem == nullptr)
	{
		return;
	}
	bAudioReady = false;
	bDirectEmissionDesired = false;
	OriginalViewPresentationGeneration = 0u;
	// No future domain tick is guaranteed after a reader loss. Snap to the safe endpoint now so a
	// disconnect or teardown during Original View cannot strand the persistent audio device at 0 gain.
	ForceRemasteredEndpoint();
	// The camera is reaped on bridge loss (UAcCameraDomain::OnBridgeLost), so release the listener
	// override now -- the PC survives, so leaving it set would strand the listener at the origin.
	ClearListener();
	// PR-F (rv-15572-8 #3): stop weather audio + reset its epoch here. The direct failed-read teardown path
	// destroys mirrors without dispatching a bInWorld=false tick (so UpdateWeatherAudio may not run to stop
	// the rig), and the weather clock resets on reconnect -- without this, the rain bed and any scheduled
	// thunder would survive the disconnect and a stale record could fire late against the new clock.
	StopWeatherAudio();
	StopNativeOriginalViewRainAudio();
	StopAmbientAudio();
	StopExteriorAudio();
	DeferredInterfaceCues.Reset();
	if (WeatherAudioRenderer)
	{
		WeatherAudioRenderer->ResetEpoch(); // reconnect re-baselines the rig against the fresh weather clock
	}
	// OnBridgeLost fires on BOTH the ordinary out-of-world / char-select dispatch (the section is
	// still mapped -- reader CONNECTED) and a real section teardown: writer-stall (after
	// Reader->Close()) or the section vanishing (both gated on !IsConnected()). Discriminate on the
	// reader's connection state:
	//   - CONNECTED (out-of-world): PRESERVE the ring baseline -- resetting every char-select frame
	//     would drop the events published across the gap (rv-19824-12 finding 1). The reader's v62
	//     epoch guard re-baselines a same-section reload (which monotonically bumps the epoch).
	//   - DISCONNECTED (real teardown): RESET. A reconnect may create a FRESH shared section whose
	//     epoch restarts at 1; if the prior session was also epoch 1 the epoch guard would see "same
	//     epoch" and pair the new (reset) seq with the stale cursor -> Pending underflow. Clearing
	//     the baseline here forces a clean re-baseline on reconnect (rv-19824-15).
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	if (Reader == nullptr || !Reader->IsConnected())
	{
		ResetBaseline();
	}
}

void UAcAudioDomain::ResetBaseline()
{
	// Fresh domain (Initialize only). A real re-baseline in steady state is the reader's epoch
	// guard's job, not this.
	SoundLastSeq = ~0u; // re-baseline the ring cursor on the next read
	SelectionLastSeq = 0u; // re-read the player's target from the fresh section
	PlayerTargetId = 0u;
	SoundEpoch = 0;     // force the reader's epoch guard to re-acquire
	CounterEpoch = 0;
	LastRingDropped = 0;
	LastRingBackstop = 0;
	LastRingNested = 0;
	bAudioReady = false;
	bHaveControl = false;
	// Real teardown (a fresh section on reconnect): drop the render baseline + any pending handshake so
	// a reconnect re-engages from scratch. Keep the session ownership latch and the monotonic mode_gen.
	bHaveBaseline = false;
	RenderBaselineSeq = 0;
	RenderEpoch = 0;
	RenderGeneration = 0;
	PresentationCutoverFrame = 0u;
	PresentationCutoverEpoch = 0u;
	RequestBaseGen = 0;
	RequestEpoch = 0;
	RequestExpectedControlGen = 0;
	RequestedMode = 0;
	NextRequestSeconds = 0.0;
	bDirectEmissionDesired = false;
	OriginalViewPresentationGeneration = 0u;
	bDirectVoicesCleaned = false;
	DiscardRetained(TEXT("reset")); // count any retained events dropped by a real teardown (rv-708-3 #1)
	StopAllOwnedVoices();           // real teardown / fresh section: stop stale voices, reset caps (rv-15572-6 #1)
	Ownership = bOwnershipLatched ? EOwnership::Idle : EOwnership::Off;
}

void UAcAudioDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (Subsystem == nullptr)
	{
		return;
	}
	UpdatePresentationMix(Dt);
	TickDirectEndpointCleanup();
	const FAcBridgeReader* Session = Subsystem->GetReader();
	bNativeInterface = Session && Session->IsNative() && (Ctx.bInWorld || AcCharacterScreens::IsEnabled());
	DropPreWorldInterfaceSounds(Ctx.bInWorld);

	// PR-B verification hook: `ac.audio.ResolveTest <decimal DID>` test-resolves one DID through the
	// registry (async), logging the outcome + counters. Edge-detected on the CVar VALUE so it fires
	// once per new value (a SetByCode clear can't override the SetByConsole write); set it to a new
	// value -- or 0 then back -- to re-fire. Independent of the bridge/world.
	TickResolveTestHook();

	TickListenerAndEnvironment(Ctx, Dt);
	TickPlayerFocus(Ctx);

	// PR-F: weather audio (rain bed + thunder) on the Weather bus. Runs every tick INDEPENDENT of the
	// client-sound REPLAY ownership + the bridge reader connection (it is Mattekar's own weather audio,
	// driven by the weather seam), so it is updated here before the ownership/reader logic below.
	// Run exterior seasonal/biome ambience before WeatherAudio so bWinterBedOwnsAmbience is fresh
	// on the same frame when the Weather wind bed decides whether to duck its light breeze layer.
	UpdateExteriorAudio(Ctx);
	UpdateWeatherAudio(Ctx);

	// Cookless deferred registry prewarm (see TickCooklessRegistryPrewarm). It needs only the sound
	// archive and the rendition route, not the bridge, so it runs from boot and character select.
	// Gated on the connection, the sliced sweep started at world entry and held ownership unarmed
	// for seconds, so the first entry's portal cue sounded late, well into portal space.
	FAcBridgeReader* Reader = Subsystem->GetReader();
	TickCooklessRegistryPrewarm(FPlatformTime::Seconds(), Reader != nullptr && Reader->IsConnected());

	if (Reader == nullptr || !Reader->IsConnected())
	{
		// Not connected this tick. Withhold readiness, but do NOT reset the ring baseline here:
		// preserving it across ordinary out-of-world / transient-disconnect ticks is required
		// (PR-A impl note). A real bridge loss resets it via OnBridgeLost; a reload is caught by
		// the reader's epoch guard.
		bAudioReady = false;
		// A native logout's session ends before its tunnel hands off to the roster; the loop
		// sounds until then. Anything else stops it.
		UpdatePortalSpaceAudio(Ctx, Reader, FPlatformTime::Seconds());
		StopNativeOriginalViewRainAudio();
		return;
	}

	const double Now = FPlatformTime::Seconds();

	// 1. Live AcAudioControl snapshot (every tick -- the domain needs current readiness/generation).
	FAcAudioControlState Control;
	const bool bControlValid = Reader->ReadAudioControl(Control) && Control.bValid;
	if (bControlValid)
	{
		RecordAudioControlSnapshot(Control);
	}

	// 2. Drive the REPLAY ownership handshake (the cutover state machine). Only when the latch is on
	//    AND we have a fresh control snapshot this tick (a churned seqlock read defers a tick, never
	//    acts on stale state). This may issue a request (Idle->Pending) or latch the render baseline +
	//    flush the retained buffer (Pending->Active) BEFORE this tick's drain, so freshly drained
	//    events are rendered, not retained.
	//
	//    Runs regardless of world state (rv-708-1 #3): the retain-until-arm invariant and arm detection
	//    must not be skipped by a transient out-of-world tick, or an event emitted after suppression but
	//    before the next in-world tick would be lost. The Idle->request START is gated on in-world
	//    inside DriveOwnership (we only begin taking ownership once in-world), but once Pending/Active
	//    the handshake advances everywhere. Actual RENDERING is gated in RenderVoice (needs a world +
	//    listener); out-of-world owned events are counted-and-dropped, never silently lost.
	const bool bNative = Reader->IsNative();
	if (bNative)
	{
		DriveNativeOwnership(Ctx);
	}
	else if (bOwnershipLatched && bControlValid)
	{
		DriveOwnership(Control, Ctx, Now);
	}
	FlushDeferredInterfaceSounds();
	if (!Ctx.bInWorld)
	{
		// The deferral covers the in-world REPLAY handshake only. A pre-world click that found
		// ownership unarmed is dropped, never replayed as a burst once the world arms it.
		DeferredInterfaceCues.Reset();
	}

	// The native worker's DAT scheduler owns ambience in both views. The P4 producer
	// continues to supply the Ambience bus for retail-backed Remastered.
	if (!bNative)
	{
		UpdateAmbientAudio(Ctx, Now);
	}

	// Native owns the whole tunnel loop. The retail path fills any tail past stock playback.
	UpdatePortalSpaceAudio(Ctx, Reader, Now);
	UpdateNativeOriginalViewRainAudio(Ctx, bNative, Now);

	// 3. Drain the sound-event ring. The reader's v62 epoch guard re-baselines across a bridge reload;
	//    a torn/lapped copy is counted (never delivered). Loss/anomaly accounting uses the bridge's
	//    authoritative CUMULATIVE header counters (never miss a dropped event) plus this reader's own
	//    lag/torn loss -- not per-event flags, which only see delivered events.
	TArray<AcSoundEvent> Events;
	FAcSoundRingStats Stats;
	const uint32 Count = Reader->ReadSoundEvents(SoundLastSeq, SoundEpoch, Events, Stats);
	EventsDrained += Count;
	AccumulateRingLossCounters(Stats);

	// 4. Consume the drained events by ownership state (see ConsumeDrainedEvents).
	ConsumeDrainedEvents(Events, Stats, Count, Control, Ctx, Now);

	// 5. Certified readiness (the ADR 0022 mode-transaction gate; see UpdateCertifiedReadiness). The native
	//    backend has no handoff to certify: DriveNativeOwnership set it.
	if (!bNative)
	{
		UpdateCertifiedReadiness(Control, bControlValid, Ctx);
	}

	LogThrottledAudioStatus(Now);
}

void UAcAudioDomain::TickDirectEndpointCleanup()
{
	if (Ownership == EOwnership::Direct && !bDirectVoicesCleaned &&
		PresentationPolicy.GetTarget() == EAcAudioPresentation::OriginalView &&
		!PresentationPolicy.IsTransitioning())
	{
		StopAllOwnedVoices();
		StopWeatherAudio();
		StopExteriorAudio();
		bDirectVoicesCleaned = true;
		UE_LOG(LogAcAudio, Log,
			TEXT("[audio] P5F direct endpoint reached; all UE-owned voices are silent"));
	}
}

void UAcAudioDomain::TickListenerAndEnvironment(const FAcFrameContextV2& Ctx, float Dt)
{
	// Listener ownership: point the AudioListener at Mattekar's camera each in-world tick, and cache its
	// pose for this tick's voice placement (the Faithful/client-resolved pan frame).
	UpdateListener(Ctx);
	bHaveListenerPose = GetListenerPose(Ctx, ListenerLocation, ListenerRotation);
	if (!bHaveListenerPose)
	{
		ListenerLocation = FVector::ZeroVector;
		ListenerRotation = FRotator::ZeroRotator;
	}
	if (Ctx.Reader && Ctx.Reader->IsNative())
	{
		AcCore::FObjectPosition Listener{};
		if (GetPresentationTarget() == EAcAudioPresentation::OriginalView && bHaveListenerPose && Ctx.World &&
			Ctx.PresentationFrame().bHavePlayerPose)
		{
			const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
			// Express the camera in the player's landblock coordinates, including indoor cells
			// beyond their block's outdoor square. The offset calculation handles adjacent blocks.
			const FVector Delta = (ListenerLocation - Frame.PlayerUeLocation) / AcUtil::AcToUe;
			const FVector Origin = Frame.PlayerAcLocalOrigin + FVector(Delta.X, -Delta.Y, Delta.Z);
			const FQuat Rotation = AcUtil::UeCameraRotationToRetail(ListenerRotation);
			Listener = {Frame.PlayerCellId,
				{static_cast<float>(Origin.X), static_cast<float>(Origin.Y), static_cast<float>(Origin.Z)},
				{static_cast<float>(Rotation.W), static_cast<float>(Rotation.X),
					static_cast<float>(Rotation.Y), static_cast<float>(Rotation.Z)}};
		}
		if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
		{
			Lobby->SetNativeOriginalViewSoundListener(Ctx.BridgeEpoch, Listener);
		}
	}
	if (GetPresentationTarget() == EAcAudioPresentation::Remastered)
	{
		// #1567: Modern environment reverb and occlusion follow the listener.
		UpdateReverbEnvironment(Ctx);
		if (Ctx.World)
		{
			UpdateVoiceOcclusion(*Ctx.World, Dt);
		}
	}
}

void UAcAudioDomain::TickPlayerFocus(const FAcFrameContextV2& Ctx)
{
	// Player focus (#1498): cache the current target so the sounds it emits -- the impact of the
	// player's swing, its reaction, its death -- share the player's concurrency rank. ReadSelection
	// copies only on change, so the cached id holds between updates.
	if (Ctx.Reader != nullptr)
	{
		FAcSelectionState Selection;
		if (Ctx.Reader->ReadSelection(SelectionLastSeq, Selection))
		{
			PlayerTargetId = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0u;
		}
	}
}

void UAcAudioDomain::RecordAudioControlSnapshot(const FAcAudioControlState& Control)
{
	// Diagnostic (Log level, change-gated so it is not per-tick spam): the audio handshake +
	// ownership state the domain observes. Confirms UE reads the same AcAudioControl the bridge
	// publishes; stays the primary readiness-debugging surface for PR-C+.
	if (!bHaveControl || Control.Generation != LastGeneration || Control.Flags != LastFlags ||
		Control.AckedModeGen != LastAckedModeGen || Control.SuppressCutoverSeq != LastCutoverSeq)
	{
		UE_LOG(LogAcAudio, Log,
			TEXT("[audio] control: epoch=%u gen=%u flags=0x%02X acked_mode=%u acked_gen=%u cutover=%u | own=%s base=%u mode_gen=%u | drained=%llu rendered=%llu center=%llu clientmix=%llu lost=%llu discard(scoped=%llu pre=%llu) late=%llu loss=%llu"),
			Control.Epoch, Control.Generation, Control.Flags, Control.AckedMode,
			Control.AckedModeGen, Control.SuppressCutoverSeq,
			GetOwnershipStateName(), RenderBaselineSeq, OwnedModeGen,
			EventsDrained, VoicesRendered, VoicesCenter, VoicesClientResolved, EmitterLost,
			ModeScopedDiscarded, PreCutoverDiscarded, LateEvents, TransportLoss);
	}
	bHaveControl = true;
	LastGeneration = Control.Generation;
	LastEpoch = Control.Epoch;
	LastFlags = Control.Flags;
	LastFaultCode = Control.FaultCode;
	LastAckedMode = Control.AckedMode;
	LastAckedModeGen = Control.AckedModeGen;
	LastCutoverSeq = Control.SuppressCutoverSeq;
}

void UAcAudioDomain::AccumulateRingLossCounters(const FAcSoundRingStats& Stats)
{
	if (Stats.bValid)
	{
		if (Stats.Epoch != CounterEpoch)
		{
			CounterEpoch = Stats.Epoch;
			LastRingDropped = 0;
			LastRingBackstop = 0;
			LastRingNested = 0;
		}
		if (Stats.RingDropped >= LastRingDropped)   { TransportLoss += Stats.RingDropped - LastRingDropped; }
		if (Stats.RingBackstop >= LastRingBackstop) { BackstopCount += Stats.RingBackstop - LastRingBackstop; }
		if (Stats.RingNested >= LastRingNested)     { NestedCount += Stats.RingNested - LastRingNested; }
		LastRingDropped = Stats.RingDropped;
		LastRingBackstop = Stats.RingBackstop;
		LastRingNested = Stats.RingNested;
	}
	TransportLoss += Stats.ReaderDropped; // this reader's own lag-resync + torn-copy loss
}

void UAcAudioDomain::ConsumeDrainedEvents(const TArray<AcSoundEvent>& Events, const FAcSoundRingStats& Stats,
	uint32 Count, const FAcAudioControlState& Control, const FAcFrameContextV2& Ctx, double Now)
{
	// 4. Consume the drained events by ownership state (each event's ring ordinal = FirstOrdinal + k).
	//    Runs regardless of world state (rv-708-1 #3): Pending ALWAYS retains (retention is world-free,
	//    so the retain-until-arm invariant holds across a transient out-of-world tick), and Active hands
	//    each owned event to RenderVoice, which renders it in-world and counts-and-drops it out-of-world
	//    (never a silent loss). The read cursor advanced in the drain above regardless.
	const uint32 PresentationGeneration = PresentationPolicy.GetCommittedGeneration();
	const bool bOriginalViewDestination =
		PresentationPolicy.GetTarget() == EAcAudioPresentation::OriginalView;
	if (Ownership == EOwnership::Active || Ownership == EOwnership::DirectPending)
	{
		RetryAwaitingEmitter(Ctx); // older than anything drained this tick
		// Deferred arm flush (rv-708-2 #2): if we armed on an out-of-world tick the retained window was
		// held rather than count-dropped; render it (split at the baseline) on the first in-world tick,
		// BEFORE this tick's drain so ordinals stay in order. FlushRetained clears the buffer.
		if (Ctx.bInWorld && RetainBuffer.Num() > 0)
		{
			FlushRetained(Ctx);
		}
		// Steady state: render owned events (ordinal >= baseline). In steady state everything is >=
		// baseline; the guard is kept so a straddling drain the tick we armed is still split correctly.
		// Out-of-world, RenderVoice counts each into OutOfWorldDropped (a documented, counted,
		// certification-excluded loss -- see RenderVoice): positional world audio cannot be placed
		// without a world/listener, and deferring it across an unbounded out-of-world gap would replay
		// it stale, so it is dropped-and-counted rather than mis-rendered.
		for (uint32 k = 0; k < Count; ++k)
		{
			const AcSoundEvent& Ev = Events[k];
			const uint32 Ordinal = Stats.FirstOrdinal + k;
			if (Ordinal >= RenderBaselineSeq)
			{
				FAcSoundVoice Voice{ Ordinal, Ev.frame_index, Ev.object_id, Ev.sound_id,
					Ev.flags, Ev.volume, Ev.ring_priority, Ev.client_pan, Ev.client_gain,
					PresentationGeneration, bOriginalViewDestination };
				Voice.SoundType = Ev.sound_type;
				RenderVoice(Voice, Ctx);
			}
			else
			{
				++PreCutoverDiscarded; // client already voiced this one
			}
		}
	}
	else if (Ownership == EOwnership::Pending)
	{
		// REPLAY_PENDING: RETAIN every drained event (never discard) until the arm token splits them.
		// A torn/lapped copy in this window (ReaderDropped>0, counted above as transport loss) leaves an
		// unrecoverable gap in the retained set -> fail the handoff and retry a fresh generation. The
		// client stays suppressed across the retry, so the lost span is genuinely lost but COUNTED.
		bool bGap = Stats.ReaderDropped > 0;
		for (uint32 k = 0; k < Count && !bGap; ++k)
		{
			const AcSoundEvent& Ev = Events[k];
			RetainBuffer.Add_GetRef(FAcSoundVoice{ Stats.FirstOrdinal + k, Ev.frame_index, Ev.object_id,
				Ev.sound_id, Ev.flags, Ev.volume, Ev.ring_priority, Ev.client_pan, Ev.client_gain,
				PresentationGeneration, bOriginalViewDestination }).SoundType = Ev.sound_type;
			if (RetainBuffer.Num() > kRetainCap)
			{
				bGap = true; // producer outran the handoff window
			}
		}
		if (bGap)
		{
			++HandoffFailures;
			UE_LOG(LogAcAudio, Warning,
				TEXT("[audio] REPLAY handoff failed (pending-window %s): retained=%d -- retrying a fresh generation"),
				Stats.ReaderDropped > 0 ? TEXT("ring overwrite") : TEXT("retain overflow"), RetainBuffer.Num());
			DiscardRetained(TEXT("handoff_failed")); // count the retained events lost with the failed handoff
			IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now,
				TEXT("handoff_failed")); // re-snapshots G0; stays Pending
		}
	}
	// Off / Idle / Direct: drain-and-discard (the read cursor already advanced). Direct deliberately
	// renders nothing because the client is the audible owner.
	else if (Count > 0u && Ctx.bInWorld && Ctx.Reader && Ctx.Reader->IsNative() &&
		(Ownership == EOwnership::Off || Ownership == EOwnership::Idle))
	{
		// #8949: on native nothing else voices these, so an unarmed owner is a silent game. Name the gate.
		WarnDroppedSound(EAcAudioDropClass::NotArmed, DescribeNativeArmBlock(Ctx));
	}
}

FString UAcAudioDomain::DescribeNativeArmBlock(const FAcFrameContextV2& Ctx) const
{
	return FString::Printf(
		TEXT("native audio owner is not armed (%s): latched=%d bus_graph=%d registry=%d/%d requested=%d failed=%d ")
		TEXT("pending_loads=%d archive_ready=%d cookless=%d output_usable=%d sound_epoch=%u"),
		GetOwnershipStateName(), bOwnershipLatched ? 1 : 0, HasBusGraph() ? 1 : 0, CountResidentRegistryWaves(),
		GetRegistryEntryCount(), bRegistryPrewarmRequested ? 1 : 0, bRegistryPrewarmFailed ? 1 : 0,
		PendingLoads.Num(), bRuntimeSoundReady ? 1 : 0, bRuntimeSoundCookless ? 1 : 0,
		IsAudioOutputUsable(Ctx) ? 1 : 0, SoundEpoch);
}

FString UAcAudioDomain::DescribeOwnerForReport() const
{
	return FString(GetOwnershipStateName()).ToLower();
}

FString UAcAudioDomain::DescribeRegistryForReport() const
{
	return FString::Printf(TEXT("%d/%d%s archive=%s"), CountResidentRegistryWaves(), GetRegistryEntryCount(),
		bRegistryPrewarmFailed ? TEXT(" failed") : TEXT(""), bRuntimeSoundReady ? TEXT("ready") : TEXT("missing"));
}

void UAcAudioDomain::WarnDroppedSound(EAcAudioDropClass Class, const FString& Detail)
{
	static const TCHAR* const ClassNames[] = {
		TEXT("not-armed"), TEXT("unresolved"), TEXT("device-declined"), TEXT("emitter-lost"), TEXT("muted")};
	static_assert(UE_ARRAY_COUNT(ClassNames) == static_cast<int32>(EAcAudioDropClass::Count));
	uint64 Count = 0;
	if (DropWarnings[static_cast<int32>(Class)].Admit(FPlatformTime::Seconds(), Count))
	{
		UE_LOG(LogAcAudio, Warning, TEXT("[audio] sound not heard (%s, %llu since the last warning): %s"),
			ClassNames[static_cast<int32>(Class)], static_cast<unsigned long long>(Count), *Detail);
	}
}

void UAcAudioDomain::UpdateCertifiedReadiness(const FAcAudioControlState& Control, bool bControlValid,
	const FAcFrameContextV2& Ctx)
{
	// 5. Certified readiness (the ADR 0022 mode-transaction gate). Rendering above proceeds at ARM
	//    (baseline latched) and does NOT wait on RING_DRAINED -- Remastered keeps playing through a
	//    drain stall. IsAudioReady() is the SEPARATE certified handoff: it additionally requires the
	//    full REPLAY flag set incl. RING_DRAINED, FAULT clear, and the acked mode_gen == our request.
	//    FAIL CLOSED on this tick's control (rv-708-1 #4): computed from the CURRENT read, so a failed
	//    seqlock read (bControlValid==false) or an epoch mismatch drops readiness rather than leaving a
	//    stale-cached "ready" standing. Require nonzero epochs that agree across the control channel,
	//    the sound ring (SoundEpoch, refreshed by the drain above), and our latched render baseline --
	//    a reload or torn cross-epoch state can never read as certified.
	const bool bEgressClean = (Control.Flags & AC_AUDIO_EGRESS_CLEAN) != 0u;
	const bool bReplayReady =
		AreRequiredAssetsReady()
		&& IsAudioOutputUsable(Ctx)
		&& bControlValid
		&& Ownership == EOwnership::Active
		&& bHaveBaseline
		&& Control.Epoch != 0u
		&& Control.Epoch == RenderEpoch
		&& Control.Epoch == SoundEpoch
		&& RequestedMode == AC_AUDIO_MODE_REPLAY
		&& (Control.Flags & AC_AUDIO_READY_REPLAY) == AC_AUDIO_READY_REPLAY
		&& (Control.Flags & AC_AUDIO_EMITTING) == 0u
		&& bEgressClean
		&& (Control.Flags & AC_AUDIO_FAULT) == 0u
		&& Control.AckedMode == AC_AUDIO_MODE_REPLAY
		&& Control.AckedModeGen == OwnedModeGen;
	const bool bDirectReady =
		bControlValid
		&& Ownership == EOwnership::Direct
		&& RequestedMode == AC_AUDIO_MODE_EMITTING
		&& Control.Epoch != 0u
		&& Control.Epoch == SoundEpoch
		&& (Control.Flags & AC_AUDIO_READY_EMITTING) == AC_AUDIO_READY_EMITTING
		&& (Control.Flags & (AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED)) == 0u
		&& bEgressClean
		&& (Control.Flags & AC_AUDIO_FAULT) == 0u
		&& Control.Generation == RequestExpectedControlGen
		&& Control.AckedMode == AC_AUDIO_MODE_EMITTING
		&& Control.AckedModeGen == OwnedModeGen;
	bAudioReady = bReplayReady || bDirectReady;
}

void UAcAudioDomain::LogThrottledAudioStatus(double Now)
{
	// Throttled heartbeat: the control line above is change-gated (silent once the handshake settles),
	// so a steady REPLAY renders voices with nothing in the log. Emit the render tally every few seconds
	// while ownership is latched so live drives are observable without a control change.
	static double NextStatusLogSeconds = 0.0;
	if (bOwnershipLatched && Now >= NextStatusLogSeconds)
	{
		NextStatusLogSeconds = Now + 5.0;
		// Full audio-subsystem status dump every 5s; a debug aid, not routine output. Verbose.
		int32 Occludable = 0;
		int32 Occluded = 0;
		for (const TPair<FName, TArray<FAcActiveVoice>>& Bus : BusVoices)
		{
			for (const FAcActiveVoice& Voice : Bus.Value)
			{
				Occludable += Voice.bOccludable ? 1 : 0;
				Occluded += (Voice.bOccludable && Voice.Occlusion >= 0.5f) ? 1 : 0;
			}
		}
		UE_LOG(LogAcAudio, Verbose,
			TEXT("[audio] status: own=%s ready=%d model=%s presentation=%s/%u gain=%.3f/%.3f ov_rendered=%llu base=%u gen=%u epoch=%u | drained=%llu rendered=%llu center=%llu clientmix=%llu lost=%llu discard(scoped=%llu boundary=%llu pre=%llu oow=%llu retain=%llu devdrop=%llu) policy(drop=%llu evict=%llu world_active=%d) faithful(rendered=%llu denied=%llu ring=%d) ambience(stb=%d decisions=%llu rendered=%llu active=%d trace=%llu/%llu terrain_miss=%llu profile_miss=%llu deferred=%llu) interface(rendered=%llu rejected=%llu active=%d) weather(rain=%d thunder=%llu pending=%d ovf=%llu) spatial(env=%s wet=%.2f bound=%d occluded=%d/%d hrtf=%d) late=%llu maxage=%llu loss=%llu resolved=%llu pending=%llu missing=%llu handoff_fail=%llu"),
			GetOwnershipStateName(), bAudioReady ? 1 : 0, IsFaithful() ? TEXT("faithful") : TEXT("modern"),
			PresentationPolicy.GetTarget() == EAcAudioPresentation::OriginalView ? TEXT("original") : TEXT("remastered"),
			PresentationPolicy.GetCommittedGeneration(), PresentationPolicy.GetRemasteredGain(),
			PresentationPolicy.GetOriginalViewGain(), OriginalViewRendered,
			RenderBaselineSeq, RenderGeneration, RenderEpoch,
			EventsDrained, VoicesRendered, VoicesCenter, VoicesClientResolved, EmitterLost, ModeScopedDiscarded, BoundaryDropped, PreCutoverDiscarded,
			OutOfWorldDropped, RetainDiscarded, DeviceDropped, PolicyDropped, PolicyEvicted, GetActiveVoiceCount(FName(TEXT("World"))),
			FaithfulRendered, FaithfulDenied, GetFaithfulRingOccupied(),
			AmbientScheduler.GetCurrentStbIndex(), AmbientDecisions, AmbientRendered,
			GetActiveVoiceCount(FName(TEXT("Ambience"))), AmbientPlacementHits, AmbientPlacementFallbacks,
			AmbientTerrainUnavailable, AmbientProfileUnavailable, AmbientResolveDeferred,
			InterfaceRendered, InterfaceRejected, GetActiveVoiceCount(FName(TEXT("Interface"))),
			(WeatherAudioRenderer && WeatherAudioRenderer->IsRainPlaying()) ? 1 : 0,
			WeatherAudioRenderer ? WeatherAudioRenderer->GetThundersRendered() : 0,
			WeatherAudioRenderer ? WeatherAudioRenderer->GetPendingThunderCount() : 0,
			WeatherAudioRenderer ? WeatherAudioRenderer->GetThunderInFlightOverflow() : 0,
			ReverbEnvironment == EAcReverbEnvironment::Dungeon ? TEXT("dungeon")
				: ReverbEnvironment == EAcReverbEnvironment::Building ? TEXT("building") : TEXT("outdoor"),
			AppliedReverbWet, ReverbBoundWorld.IsValid() ? 1 : 0, Occluded, Occludable,
			(bBinauralRouteValid && IsHeadphones3D()) ? 1 : 0,
			LateEvents, MaxConsumerAgeFrames, TransportLoss, SoundsResolved, SoundsPending, SoundsMissing, HandoffFailures);

		// The full dump above is Verbose, but it is the only place the real loss counters
		// surface. Emit a compact default-visible Warning whenever they advance, so dropped
		// audio is not silent. Gated by the 5s status cadence, so it cannot flood.
		const uint64 AudioLossTotal = static_cast<uint64>(EmitterLost) + DeviceDropped
			+ SoundsMissing + HandoffFailures + TransportLoss;
		if (AudioLossTotal > PrevAudioLossWarnedTotal)
		{
			UE_LOG(LogAcAudio, Warning,
				TEXT("[audio] loss counters advanced: lost=%llu devdrop=%llu missing=%llu handoff_fail=%llu transport_loss=%llu (full [audio] status is Verbose)"),
				static_cast<unsigned long long>(EmitterLost), static_cast<unsigned long long>(DeviceDropped),
				static_cast<unsigned long long>(SoundsMissing), static_cast<unsigned long long>(HandoffFailures),
				static_cast<unsigned long long>(TransportLoss));
			PrevAudioLossWarnedTotal = AudioLossTotal;
		}
	}
}

void UAcAudioDomain::StopPortalSpaceAudio()
{
	if (bPortalFillActive)
	{
		StopVoicesByDid(kPortalSpaceLoopDid);
		UE_LOG(LogAcAudio, Verbose, TEXT("[audio] portal-space loop stop: did=0x%08X"), kPortalSpaceLoopDid);
		bPortalFillActive = false;
	}
	PortalFillLastSeconds = 0.0;
}

void UAcAudioDomain::UpdatePortalSpaceAudio(const FAcFrameContextV2& Ctx, const FAcBridgeReader* Reader,
	double NowSeconds)
{
	UAcTeleportGate* const Gate = Subsystem ? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	const bool bConnected = Reader && Reader->IsConnected();
	const bool bNative = Reader && Reader->IsNative();
	const bool bHolding = bConnected && Gate && Gate->IsHoldingPortalSpaceVisual()
		&& Ownership == EOwnership::Active && Ctx.bInWorld;
	// A native logout tears the session down (reader disconnected, ownership reset to Idle) while its tunnel
	// is still on screen. The loop is UE's own presentation there, so it follows the visual alone (#7338).
	const bool bWorldExit = bNative && bOwnershipLatched && Gate && Gate->IsHoldingWorldExitPortalVisual();
	FAcTeleportState Teleport{};
	if (bHolding && !bNative)
	{
		// Fresh stock client mode avoids doubling a returning client's own dispatch during a chained hold.
		Reader->ReadTeleport(Teleport);
	}
	const bool bWantsLoop = WantsPortalSpaceLoop(bHolding, bNative, Teleport) || bWorldExit;
	if (!bWantsLoop)
	{
		StopPortalSpaceAudio();
		return;
	}
	// Re-emit at the loop wave's own duration so each fill begins as the previous ends; fall back to a
	// fixed cadence until the wave is resident (a huge duration = a looping asset, ignored via the clamp).
	double Cadence = kPortalFillFallbackCadenceSeconds;
	const bool bOriginalView = PresentationPolicy.GetTarget() == EAcAudioPresentation::OriginalView;
	if (const USoundWave* const Wave = ResolveSound(kPortalSpaceLoopDid, bNative && bOriginalView))
	{
		const double Duration = Wave->GetDuration();
		if (Duration > 0.05 && Duration < 30.0)
		{
			Cadence = Duration;
		}
	}
	if (!ShouldEmitPortalFill(bWantsLoop, NowSeconds, PortalFillLastSeconds, Cadence))
	{
		return;
	}
	// Re-emit the client's portal-space loop verbatim -- from-center 2D (object 0, flags 0) at pan 0 /
	// gain -1000, priority 1.0, volume 0.3, the parameters the client dispatched it with -- through the
	// ordinary voice path, so it renders identically to the client's own dispatches, just continued
	// through the gate's tail. FrameIndex is the current accepted frame so it is not counted as late.
	const uint64 CurFrame = Subsystem ? Subsystem->GetLastAcceptedFrameIndex() : 0;
	const uint32 PresentationGeneration = PresentationPolicy.GetCommittedGeneration();
	FAcSoundVoice Voice{ /*Ordinal*/ 0u, CurFrame, /*ObjectId*/ 0u, kPortalSpaceLoopDid,
		/*Flags*/ 0u, /*Volume*/ 0.3f, /*Priority*/ 1.0f, /*ClientPan*/ 0, /*ClientGain*/ -1000,
		PresentationGeneration, bOriginalView };
	Voice.bWorldIndependent = bWorldExit;
	if (bNative)
	{
		// There is no Native ring delivery to acknowledge for this local voice.
		const EVoiceDisposition Disposition = RenderVoiceInternal(Voice, Ctx);
		if (Disposition == EVoiceDisposition::Unresolved)
		{
			return;
		}
		UE_LOG(LogAcAudio, Verbose, TEXT("[audio] Native portal-space loop: did=0x%08X vol=%.3f gain=%d ov=%d -> %s"),
			Voice.SoundId, Voice.Volume, Voice.ClientGain, bOriginalView, VoiceDispositionName(Disposition));
	}
	else
	{
		RenderVoice(Voice, Ctx);
	}
	PortalFillLastSeconds = NowSeconds;
	bPortalFillActive = true;
}

bool UAcAudioDomain::IsFaithful() const
{
	const int32 Override = CVarAudioFaithful.GetValueOnGameThread();
	return Override >= 0
		? Override != 0
		: UMattekarPlayerSettings::Get()->GetAudioFidelity() == EAcAudioFidelity::Faithful;
}

void UAcAudioDomain::StopNativeOriginalViewRainAudio()
{
	if (NativeRainNextSeconds > 0.0)
	{
		StopVoicesByDid(kStormSkyRainDid);
		NativeRainNextSeconds = 0.0;
		UE_LOG(LogAcAudio, Verbose, TEXT("[audio] Native Original View rain stop: did=0x%08X"), kStormSkyRainDid);
	}
}

void UAcAudioDomain::UpdateNativeOriginalViewRainAudio(const FAcFrameContextV2& Ctx, bool bNative, double NowSeconds)
{
	const bool bNativeOriginalView = bNative && Ctx.bInWorld && Ownership == EOwnership::Active &&
		GetPresentationTarget() == EAcAudioPresentation::OriginalView;
	if (!bNativeOriginalView || !Ctx.Frame)
	{
		StopNativeOriginalViewRainAudio();
		return;
	}
	const TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> WorldContext =
		Ctx.PresentationProvider.GetWorldPresentationContext();
	const UAcTeleportGate* const Gate = Subsystem->GetDomain<UAcTeleportGate>();
	const bool bSkyExposed = WorldContext && WorldContext->bCoherent && WorldContext->bInWorld &&
		WorldContext->bHavePlayerLandblock && !WorldContext->bSuppressOverworld &&
		(!Gate || !Gate->IsHolding());
	if (!WantsNativeOriginalViewRain(bNativeOriginalView, bSkyExposed, Ctx.Frame->weather))
	{
		StopNativeOriginalViewRainAudio();
		return;
	}
	if (NowSeconds < NativeRainNextSeconds)
	{
		return;
	}
	const FAcSoundVoice Voice{ /*Ordinal*/ 0u, Subsystem->GetLastAcceptedFrameIndex(), /*ObjectId*/ 0u,
		kStormSkyRainDid, /*Flags*/ 0u, /*Volume*/ 0.1f, /*Priority*/ 1.0f, /*ClientPan*/ 0,
		/*ClientGain*/ -2000, PresentationPolicy.GetCommittedGeneration(), /*bOriginalView*/ true };
	// This local sky voice has no native sound-ring delivery to acknowledge.
	const EVoiceDisposition Disposition = RenderVoiceInternal(Voice, Ctx);
	if (Disposition != EVoiceDisposition::Unresolved)
	{
		NativeRainNextSeconds = NowSeconds + kStormSkyRainCadenceSeconds;
		UE_LOG(LogAcAudio, Verbose, TEXT("[audio] Native Original View rain: did=0x%08X vol=%.3f gain=%d -> %s"),
			Voice.SoundId, Voice.Volume, Voice.ClientGain, VoiceDispositionName(Disposition));
	}
}

void UAcAudioDomain::StopWeatherAudio()
{
	// Thin delegator: the rig + its state live on the owned weather-audio renderer (PR-F).
	if (WeatherAudioRenderer)
	{
		WeatherAudioRenderer->Stop();
	}
}

void UAcAudioDomain::UpdateWeatherAudio(const FAcFrameContextV2& Ctx)
{
	// Thin delegator (PR-F): resolve the audible-owner gate + authored Weather bus here (unchanged inputs);
	// the renderer drives the rain bed + thunder exactly as before.
	if (WeatherAudioRenderer)
	{
		const bool bMattekarAudible = GetPresentationTarget() == EAcAudioPresentation::Remastered &&
			(Ownership == EOwnership::Active || Ownership == EOwnership::DirectPending);
		WeatherAudioRenderer->Update(Ctx, Weather, GetBusClass(FName(TEXT("Weather"))), bMattekarAudible,
			bWinterBedOwnsAmbience);
	}
}

void UAcAudioDomain::StopExteriorAudio()
{
	StopCrickets();
	if (ShoGateBellAudio)
	{
		ShoGateBellAudio->Stop();
	}
	if (SurfAudio)
	{
		SurfAudio->Stop();
	}
	if (FreshwaterAudio)
	{
		FreshwaterAudio->Stop();
	}
	if (WadingAudio)
	{
		WadingAudio->Stop();
	}
	if (WinterAudio)
	{
		WinterAudio->Stop();
	}
	if (SpringDawnAudio)
	{
		SpringDawnAudio->Stop();
	}
	bWinterBedOwnsAmbience = false;
}

void UAcAudioDomain::UpdateExteriorAudio(const FAcFrameContextV2& Ctx)
{
	UWorld* const World = Ctx.World;
	const bool bAudible = GetPresentationTarget() == EAcAudioPresentation::Remastered &&
		(Ownership == EOwnership::Active || Ownership == EOwnership::DirectPending) &&
		Ctx.bInWorld && World && bHaveListenerPose &&
		FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(Ctx.WorldPresentation().bSuppressOverworld);
	if (!bAudible)
	{
		StopExteriorAudio();
		return;
	}

	static const FName Ambience(TEXT("Ambience"));
	UpdateCrickets(*World, Weather ? Weather->GetMeadowActivity() : 0.0f);
	if (SpringDawnAudio)
	{
		SpringDawnAudio->Update(Ctx, GetBusClass(Ambience), Season, Weather, WorldStreamer, Assets);
	}
	if (SurfAudio && FreshwaterAudio)
	{
		USoundClass* const Bus = GetBusClass(Ambience);
		if (WorldStreamer && Assets && Assets->WeatherMPC && Bus)
		{
			const auto Spawn = [this, World, Bus](USoundWave& Wave, const FVector& Location, float Volume)
			{
				UAudioComponent* Voice = nullptr;
				SpawnBusVoice(World, &Wave, Bus, Ambience, EBusVoiceMix::Attenuated, Location, 0.2f, Volume,
					false, 0, false, 0, EAcVoiceClass::Idle, false, &Voice);
				return Voice;
			};
			SurfAudio->Update(*World, *WorldStreamer, *Assets->WeatherMPC, *Bus, ListenerLocation, Spawn);
			FreshwaterAudio->Update(*World, *WorldStreamer, *Assets->WeatherMPC, ListenerLocation, Spawn);
		}
		else
		{
			SurfAudio->Stop();
			FreshwaterAudio->Stop();
		}
	}

	// #8649: the player's step sounds keep the time of the animation the player sees, and stop in the air.
	FAcFootfall Footfall;
	if (WinterAudio)
	{
		const FAcAnimatedObjectPresentationFrameV1* Player = Ctx.PresentationFrame().FindObject(Ctx.PlayerGuid);
		const FAcActorMirrorState* PlayerState = CharacterPresentation
			? CharacterPresentation->GetPresentationStates().Find(Ctx.PlayerGuid) : nullptr;
		Footfall = WinterAudio->AdvanceFootfall(Ctx.Reader,
			PlayerState ? PlayerState->DisplayAnimationCursor : FAcAnimationCursorSampler::FSample{},
			Player ? Player->Object.anim_state : 0u, Ctx.PresentationNowSeconds);
	}
	const FName WorldBusName(TEXT("World"));
	USoundClass* const WorldBus = GetBusClass(WorldBusName);
	if (WadingAudio)
	{
		if (Water && WorldBus)
		{
			const FAcWaterWadingWakeV1& Wake = Water->GetPlayerWadingWake();
			const FVector Location = Wake.GetSurfaceAbsoluteCm() - FVector(World->OriginLocation);
			WadingAudio->Update(Wake, Location, World->GetDeltaSeconds(), Footfall,
				[this, World, WorldBus, WorldBusName, &Location](USoundWave& Wave, float Volume)
				{
					UAudioComponent* Voice = nullptr;
					SpawnBusVoice(World, &Wave, WorldBus, WorldBusName, EBusVoiceMix::Attenuated, Location, 0.7f, Volume,
						false, 0, false, 0, EAcVoiceClass::Idle, true, &Voice);
					return Voice;
				});
		}
		else
		{
			WadingAudio->Stop();
		}
	}
	const AcShoGateBells::FWind Wind = UAcShoGateBellAudio::ReadWind(*World, Assets ? Assets->BiomeMotionMPC : nullptr);
	UpdateSeasonAudio(Ctx, AcWindGust::FState{Wind.Wind, Wind.PhaseOffset, Wind.SnowBlend}, Footfall);

	if (!ShoGateBellAudio || !WorldBus)
	{
		if (ShoGateBellAudio)
		{
			ShoGateBellAudio->Stop();
		}
		return;
	}
	ShoGateBellAudio->Update(*World, Wind, World->GetTimeSeconds(), ListenerLocation,
		[this, World, WorldBus, WorldBusName](USoundWave& Wave, const FVector& Location, float Volume)
		{
			// An ambient voice class: a crowded fight never loses a voice to the bells.
			UAudioComponent* Voice = nullptr;
			SpawnBusVoice(World, &Wave, WorldBus, WorldBusName, EBusVoiceMix::Attenuated, Location, 0.2f, Volume,
				false, 0, false, 0, EAcVoiceClass::Idle, false, &Voice);
			return Voice;
		});
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeOriginalViewRainGateTest,
	"Mattekar.Audio.NativeOriginalViewRainGate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeOriginalViewRainGateTest::RunTest(const FString& Parameters)
{
	AcWeather Weather{};
	Weather.kind = AC_WEATHER_KIND_RAIN;
	TestFalse(TEXT("unpublished weather has no rain bed"), WantsNativeOriginalViewRain(true, true, Weather));
	Weather.flags = AC_WEATHER_VALID;
	TestFalse(TEXT("disabled weather has no rain bed"), WantsNativeOriginalViewRain(true, true, Weather));
	Weather.flags |= AC_WEATHER_ENABLED;
	TestTrue(TEXT("exposed Native Original View plays rain"), WantsNativeOriginalViewRain(true, true, Weather));
	TestFalse(TEXT("shelter or portal space blocks the sky bed"), WantsNativeOriginalViewRain(true, false, Weather));
	TestFalse(TEXT("other audio owners do not schedule the sky bed"), WantsNativeOriginalViewRain(false, true, Weather));
	Weather.kind = AC_WEATHER_KIND_CLEAR;
	TestFalse(TEXT("clear weather ends the bed"), WantsNativeOriginalViewRain(true, true, Weather));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalSpaceFillCadenceTest,
	"Mattekar.Audio.PortalSpaceFillCadence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalSpaceFillCadenceTest::RunTest(const FString&)
{
	FAcTeleportState Teleport{};
	TestTrue(TEXT("Native starts during the tunnel without a stock mode publication"),
		WantsPortalSpaceLoop(true, true, Teleport));
	TestFalse(TEXT("Native stops at the visual end even without a stock mode publication"),
		WantsPortalSpaceLoop(false, true, Teleport));
	TestFalse(TEXT("retail fill requires a fresh client mode"),
		WantsPortalSpaceLoop(true, false, Teleport));
	Teleport.bClientModeValid = true;
	Teleport.bClientInPortalSpace = true;
	TestFalse(TEXT("retail fill does not overlap stock portal dispatches, including a chained entry"),
		WantsPortalSpaceLoop(true, false, Teleport));
	Teleport.bClientInPortalSpace = false;
	TestTrue(TEXT("retail still fills a tunnel held after the stock loop ends"),
		WantsPortalSpaceLoop(true, false, Teleport));

	// Idle latch (Last <= 0): the first tick the gate wants a fill emits immediately, so the loop resumes
	// the instant the client's own dispatches stop -- no silent lead-in on the held tail.
	TestTrue(TEXT("first fill after the client stops emits immediately"),
		ShouldEmitPortalFill(true, 100.0, 0.0, 1.5));
	// Steady state: hold one cadence between emits.
	TestFalse(TEXT("within the cadence, no second emit"),
		ShouldEmitPortalFill(true, 100.5, 100.0, 1.5));
	TestTrue(TEXT("well past a cadence re-emits"),
		ShouldEmitPortalFill(true, 103.0, 100.0, 1.5));
	TestTrue(TEXT("the cadence boundary re-emits (>=)"),
		ShouldEmitPortalFill(true, 101.5, 100.0, 1.5));
	// The gate gate-keeps: no fill outside the held tail, even when a cadence has elapsed or from idle.
	TestFalse(TEXT("no fill when the gate does not want one"),
		ShouldEmitPortalFill(false, 103.0, 100.0, 1.5));
	TestFalse(TEXT("no fill when the gate does not want one, even from idle"),
		ShouldEmitPortalFill(false, 100.0, 0.0, 1.5));
	return true;
}
#endif
