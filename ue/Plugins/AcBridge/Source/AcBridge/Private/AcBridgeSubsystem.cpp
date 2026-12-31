#include "AcBridgeSubsystem.h"
#include "AcAheadAllowance.h"
#include "AcCharacterSceneDomain.h"
#include "AcBridgeReader.h"
// The implicit FAcBridgeReader ctor needs Scratch complete at its sole construction site.
#include "AcBridgeReaderScratch.h"
#include "AcBridgeInput.h"
#include "AcAssetLibrary.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcPresentationFrameDomain.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCharacterLodDomain.h"
#include "AcEffectsDomain.h"
#include "AcFarTerrainDomain.h"
#include "AcTerrainHighlightDomain.h"
#include "AcWeaponElementDomain.h"
#include "AcSpellEffectDomain.h"
#include "AcSpellGroundDomain.h"
#include "AcSpellWakeDomain.h"
#include "AcSpringPetalDomain.h"
#include "AcWorldStreamer.h"
#include "AcVegetationWindDomain.h"
#include "AcCameraDomain.h"
#include "AcAutopilotDomain.h"
#include "AcCinematicCameraDomain.h"
#include "AcRetailCameraDomain.h"
#include "AcRigShadowDomain.h"
#include "AcLightingController.h"
#include "AcSurfaceResponseDomain.h"
#include "AcBiomeDressingDomain.h"
#include "AcWaterDomain.h"
#include "AcWeatherDomain.h"
#include "AcWinterBreathDomain.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcAudioDomain.h"
#include "AcMusicDomain.h"
#include "AcOverlayComposite.h"
#include "AcLegacyViewDomain.h"
#include "AcCursorDomain.h"
#include "AcPickDebugDomain.h"
#include "AcWindDebugDomain.h"
#include "AcWorldPick.h"
#include "AcMarkerMirror.h"
#include "AcUiModel.h"
#include "AcFrameRateDomain.h"
#include "AcUiWindowManager.h"
#include "AcEditHudDomain.h"
#include "AcJumpBarDomain.h"
#include "AcVitalsDomain.h"
#include "AcNotificationsDomain.h"
#include "AcWorldTooltipDomain.h"
#include "AcCharacterDomain.h"
#include "AcTitleDomain.h"
#include "AcHousingDomain.h"
#include "AcLinkStatusDomain.h"
#include "AcRynthPanelsDomain.h"
#include "AcRynthWorldDomain.h"
#include "AcLobbyDomain.h"
#include "AcPreWorldDomain.h"
#include "AcInventoryDomain.h"
#include "AcPaperDollPortraitDomain.h"
#include "AcCraftingDomain.h"
#include "AcTargetedUseDomain.h"
#include "AcItemShortcutDomain.h"
#include "AcActionBarDomain.h"
#include "AcRadarDomain.h"
#include "AcRemoteArrowDomain.h"
#include "AcTargetHudDomain.h"
#include "AcExaminePreviewDomain.h"
#include "AcSelectionIndicatorDomain.h"
#include "AcFloatingCombatTextDomain.h"
#include "AcNameplateDomain.h"
#include "AcChatDomain.h"
#include "AcFindTargetDomain.h"
#include "AcRetailCombatPanelDomain.h"
#include "AcRetailEnvPanelDomain.h"
#include "AcRetailExaminationDomain.h"
#include "AcRetailIndicatorsDomain.h"
#include "AcRetailJournalDomain.h"
#include "AcRetailMapDomain.h"
#include "AcRetailMiniGameDomain.h"
#include "AcRetailOptionsDomain.h"
#include "AcRetailSocialDomain.h"
#include "AcRetailSpellbookDomain.h"
#include "AcRetailEffectsDomain.h"
#include "AcRetailToolbarDomain.h"
#include "AcRetailUiDomain.h"
#include "AcUiModDomain.h"
#include "AcSeasonDomain.h"
#include "AcWinterFestiveDomain.h"
#include "AcPlacedContent.h"
#include "AcSettingsDomain.h"
#include "AcSocialDomain.h"
#include "AcServerDialogDomain.h"
#include "AcBarberDomain.h"
#include "AcTradeDomain.h"
#include "AcMiniGameDomain.h"
#include "AcBookDomain.h"
#include "AcInscriptionDomain.h"
#include "AcMagicDomain.h"
#include "AcJournalDomain.h"
#include "AcMapDomain.h"
#include "AcCharacterLookDomain.h"
#include "AcMenuBarDomain.h"
#include "AcTeleportGate.h"
#include "AcLowHealthWarningDomain.h"
#include "AcStatusOnlyDomain.h"
#include "AcMessageShadowDomain.h"
#include "AcWriterStartToken.h"
#include "AcFrameContext.h"
#include "AcGamepadControlsDomain.h"
#include "AcGamepadVibrationDomain.h"
#include "AcGamepadWheelDomain.h"
#include "AcGamepadCrossDomain.h"
#include "AcGamepadCursorDomain.h"
#include "AcGamepadPlayerDomain.h"
#include "AcGamepadSpellsDomain.h"
#include "AcGamepadTypingDomain.h"
#include "AcGamepadUseHintDomain.h"
#include "AcGamepadLockOnDomain.h"
#include "AcGamepad.h"
#include "AcDomainProfile.h"
#include "AcWorldTeardownHelpers.h"
#include "AcWorldHibernateRenderer.h"
#include "Util/AcFrameMath.h"
#include "Util/AcPresentationAssetLoad.h"

#include "Engine/World.h"
#include "Engine/Engine.h"   // GEngine->AddOnScreenDebugMessage (protocol-mismatch banner)
#include "Misc/PackageName.h"  // FPackageName::IsTempPackage (the standalone placeholder world)
#include "Components/LightComponent.h"
#include "SceneInterface.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngine.h"
#endif
#include "ac_bridge_writer_liveness.h"  // writer starved-vs-gone predicate (#1442)
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>                // OpenProcess/GetProcessTimes: writer process-instance token (#1442)
#include "Windows/HideWindowsPlatformTypes.h"
#include "AcBridgeLog.h"

using AcUtil::AcToUe;             // AC meters -> UE centimeters (Util/AcFrameMath.h)
using AcUtil::AcLandblockMeters;  // a landblock is 8x8 cells of 24m

const UPackage* AcWorldTeardown::GetPluginPackage()
{
	static const UPackage* const Package = UAcBridgeSubsystem::StaticClass()->GetPackage();
	return Package;
}

namespace
{
	constexpr double WriterStallTimeoutSeconds = 3.0; // frame_index idle => writer gone

	// The writer's process-instance token (AcWriterStartToken.h). Callers use it both to hold a
	// starved-but-live writer and to tell a reused pid from the original process we were
	// mirroring. (#1442)
	uint64 QueryWriterStartToken(uint32 Pid)
	{
		return AcQueryWriterStartToken(Pid);
	}

	// (AcLightingController.cpp drives the lighting tick and AcLightingControllerSun.cpp owns
	// sun/atmosphere application and its local CVars. The streaming constants moved to AcWorldStreamer.cpp
	// with the world-streamer extraction, P5. The ac.Light* point-light scale CVars moved to the
	// AcObjectMirror implementation with the object-mirror extraction, P6.)

	// World-origin rebasing (shadow fix): AC world coords reach ~32-49km, where CSM shadow-map
	// depth precision fails (verified 2026-07-05: identical light+mesh casts shadows at the origin
	// but not at 32km). The mirror re-centers the world origin on the view when it drifts past this
	// radius (meters), keeping rendered coords small so dynamic shadows work. Larger = fewer rebases
	// but content further from origin; must stay well under ~20km including the streaming radius.
	TAutoConsoleVariable<float> CVarShadowRebaseThresholdM(TEXT("ac.ShadowRebaseThresholdM"), 2000.0f,
		TEXT("View-drift radius (m) that triggers a world-origin rebase so CSM shadows keep working."));

	// Per-domain dispatch cost. The existing ac.stream.Profile lines only cover each system's
	// SPAWN time, so a domain that is slow for any other reason is invisible in them -- and the
	// engine sees the whole dispatch as one un-scoped `Self` under UAcBridgeSubsystem in
	// `stat dumpframe`. This attributes the tick to the domains that actually spent it.
	TAutoConsoleVariable<int32> CVarDomainProfile(TEXT("ac.domains.Profile"), 0,
		TEXT("Log per-domain TickDomain cost each tick (0=off, 1=domains over ac.domains.ProfileMinMs). Turning it off "
			 "logs every domain's mean over the window it was on ([domain-prof] mean)."));
	TAutoConsoleVariable<float> CVarDomainProfileMinMs(TEXT("ac.domains.ProfileMinMs"), 1.0f,
		TEXT("Minimum per-domain tick cost (ms) reported by ac.domains.Profile; below 0, no per-tick line (the window's "
			 "means only, without the per-frame log cost)."));

	// Camera collision is configured by the streamer/mirror and consumed by UAcCameraDomain.
}

bool AcDomainProfile::IsEnabled()
{
	return CVarDomainProfile.GetValueOnAnyThread() != 0;
}

void UAcBridgeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Lobby = NewObject<UAcLobbyDomain>(this);
	const bool bNative = UAcLobbyDomain::IsNativeBackendRequested();
	AcGamepad::SetSessionBackend(bNative);
	Reader = new FAcBridgeReader(bNative ? Lobby.Get() : nullptr);
	HibernateRenderer = new FAcWorldHibernateRenderer();
	Input = NewObject<UAcBridgeInput>(this);
	Input->Init(bNative ? Lobby.Get() : nullptr);
	// Zeroed once: ReadFrame copies only the published prefix of each array (issue #1268), so
	// the tails past the counts are never written afterwards. Consumers bound their reads by
	// the same counts; this only keeps those bytes defined rather than heap garbage.
	FrameBuffer.SetNumZeroed(sizeof(AcBridgeFrame));
	AnimationPartBuffer.SetNumZeroed(sizeof(AcAnimationPartFrame));
	TranslucencyBuffer.SetNumZeroed(sizeof(AcTranslucencyFrame));
	AttachmentBuffer.SetNumZeroed(sizeof(AcAttachmentFrame));
	// Domain registration (ADR 0010): registration order IS the tick order IS the dependency
	// order. P1 registered the asset library; P2 added the D3DService marker mirror; P3 the
	// Decal overlay composite (before the markers, per the ADR's final order); P4 the lighting
	// controller; P5 the world streamer; P6 completes the ADR's final order (assets, mirror,
	// streamer, lighting, overlay, markers) with the object mirror, slotted right after the
	// asset library: the streamer's spawn paths and the marker mirror's anchors depend on it,
	// and pre-extraction the inline mirror loop ran before streaming. ADR 0033 P1 moves the
	// editorless runtime cache immediately before the asset library so the latter can advertise
	// the typed service only after its provider dependency has initialized.
	// ADR 0020 P1: the roster must tick before every world-dependent domain
	// while the client is connected but has not entered the world.
	// Editorless archive residency is an asset-provider dependency. Its worker tasks never
	// touch UObjects; bounded game-thread commits happen before every world consumer.
	RuntimeContentCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	// ADR 0033 P3: the runtime-skeletal cache joins the bridge-independent provider prefix
	// immediately after the static runtime cache and before the asset library, so both caches
	// drain worker prepares and bounded commits ahead of every world consumer (the character
	// presentation domain, registered later, advertises its skeletal service only once this
	// cache has opened the validated archive).
	RuntimeSkeletalCache = NewObject<UAcRuntimeSkeletalCacheDomain>(this);
	// ADR 0033 P3 envcells: a second static-content cache dedicated to the EnvCell shape corpus,
	// joining the same bridge-independent provider prefix. Registered after the setup-mesh cache so
	// GetDomain<UAcRuntimeContentCacheDomain>() keeps returning that one; the asset library takes
	// this instance via GetRuntimeEnvCellCache and configures it with the envcell shape archive.
	RuntimeEnvCellCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	// ADR 0033 P3 effects/particles: a third dedicated static-content cache for the particle GfxObj
	// mesh corpus, on the same bridge-independent provider prefix. Registered after the setup-mesh
	// cache so GetDomain<UAcRuntimeContentCacheDomain>() keeps returning that one; the asset library
	// takes this instance via GetRuntimeParticleCache and configures it with the particle mesh corpus.
	RuntimeParticleCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	// ADR 0033 P3 Interface Art: a fourth dedicated static-content cache for the spell-icon ACTX
	// corpus, on the same bridge-independent provider prefix. It serves standalone runtime textures
	// (the by-key texture path) rather than bound meshes. Registered after the setup-mesh cache so
	// GetDomain<UAcRuntimeContentCacheDomain>() keeps returning that one; the asset library takes this
	// instance via GetRuntimeSpellIconCache and configures it with the spell-icon corpus.
	RuntimeSpellIconCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	// ADR 0033 P3 Interface Art: a fifth dedicated static-content cache for the item-icon ACTX corpus
	// (the full 0x06 namespace), on the same provider prefix. Another standalone by-key texture cache;
	// the asset library takes this instance via GetRuntimeItemIconCache.
	RuntimeItemIconCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	// Issue #1437: a dedicated static-content cache for the celestial-art ACTX corpus (sun/moon
	// disc textures keyed by GfxObj DID). Same standalone by-key texture path as the icon caches;
	// the asset library takes this instance via GetRuntimeCelestialArtCache.
	RuntimeCelestialArtCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	AssetLibrary = NewObject<UAcAssetLibrary>(this);
	Domains.Add(RuntimeContentCache);
	Domains.Add(RuntimeSkeletalCache);
	Domains.Add(RuntimeEnvCellCache);
	Domains.Add(RuntimeParticleCache);
	Domains.Add(RuntimeSpellIconCache);
	Domains.Add(RuntimeItemIconCache);
	Domains.Add(RuntimeCelestialArtCache);
	Domains.Add(AssetLibrary);
	Domains.Add(NewObject<UAcPresentationFrameDomain>(this));
	// ADR 0054: the lobby before the pre-world, which asks it whether a lost client returns there.
	Domains.Add(Lobby);
	Domains.Add(NewObject<UAcPreWorldDomain>(this));
	// The world behind character select (#9476): the pre-world domain says which.
	CharacterScene = NewObject<UAcCharacterSceneDomain>(this);
	Domains.Add(CharacterScene);
	// ADR 0059: drain the message ring before any domain reads the optional core state.
	Domains.Add(NewObject<UAcMessageShadowDomain>(this));
	// Retain current-player options before Weather and the presentation/UI consumers read them.
	Domains.Add(NewObject<UAcSettingsDomain>(this));
	// ADR 0062: the effective season reads only settings, the asset library's World Art request and Original View's
	// mode, so it resolves before every presentation reader (the mirror, streamer, far terrain, weather, surface
	// response and biome dressing).
	Domains.Add(NewObject<UAcSeasonDomain>(this));
	// Rigs that hold still keep their shadow pages (#9677); the object mirror hands it each rig it spawns.
	Domains.Add(NewObject<UAcRigShadowDomain>(this));
	Domains.Add(NewObject<UAcObjectMirror>(this));
	Domains.Add(NewObject<UAcCharacterPresentationDomain>(this));
	// The crowd budget for the remastered creatures character presentation binds (#4527).
	Domains.Add(NewObject<UAcCharacterLodDomain>(this));
	Domains.Add(NewObject<UAcEffectsDomain>(this));
	// Issue #3244: draws elemental weapon effects from the census the Effects domain consumed this tick.
	Domains.Add(NewObject<UAcWeaponElementDomain>(this));
	// Issue #4742: draws Remastered spell projectiles from the same census.
	Domains.Add(NewObject<UAcSpellEffectDomain>(this));
	// Issue #4951: lays the wakes of the missiles the mirror placed this tick into the wind. The weapon effects
	// above sample them a frame behind, as every reader after it does this frame.
	Domains.Add(NewObject<UAcSpellWakeDomain>(this));
	// Issue #1604: the streamer and the biome dressing hand their trees and ground cover to the
	// wind budget as they build them, so it registers first; it reads only those components.
	Domains.Add(NewObject<UAcVegetationWindDomain>(this));
	Domains.Add(NewObject<UAcWorldStreamer>(this));
	// #7916: winter's festive placements stand in the landblocks the streamer has built, and its window lamps ride the
	// rooms the streamer builds; it reads the season (registered above) and the streamer.
	// The window dusk curve uses UAcLightingController's previous-frame sun height; the gradual fade tolerates it (ADR 0010).
	Domains.Add(NewObject<UAcWinterFestiveDomain>(this));
	// #8413: the accessibility terrain highlights read the streamer's terrain record and its origin rebase.
	Domains.Add(NewObject<UAcTerrainHighlightDomain>(this));
	// #2892 P2: the character autopilot steers from this frame's player pose (after the streamer's
	// origin rebase); its movement goes out with the next input publish.
	Domains.Add(NewObject<UAcAutopilotDomain>(this));
	// The cinematic camera computes this frame's pose (after the streamer's origin rebase) before
	// the camera domain, which applies it to its own camera actor.
	Domains.Add(NewObject<UAcCinematicCameraDomain>(this));
	// Camera collision must see this tick's streamed geometry; markers must see this
	// tick's camera. Keep the camera between those dependencies in the domain order.
	Domains.Add(NewObject<UAcCameraDomain>(this));
	// #2892 P3: sends the camera UAcCameraDomain just placed to the hidden retail client while the
	// cinematic camera owns the view, so it reads that domain's actor after its tick.
	Domains.Add(NewObject<UAcRetailCameraDomain>(this));
	Domains.Add(NewObject<UAcWeatherDomain>(this));
	// #7944 / #8379: winter breath reads the mirrored actors, the season, the streamer's snow climate,
	// this frame's camera and the weather's wind.
	Domains.Add(NewObject<UAcWinterBreathDomain>(this));
	// #8031: spring petals read the season, the streamer's host trees and terrain, this frame's camera and the wind.
	Domains.Add(NewObject<UAcSpringPetalDomain>(this));
	// ADR 0029 P1: normalize mover/source-pose contacts once after Weather and before
	// SurfaceResponse consumes them for snow. Later Biome/Water consumers read the same frame.
	Domains.Add(NewObject<UAcEnvironmentInteractionDomain>(this));
	// Weather surface response (ADR 0016): consumes UAcWeatherDomain's smoothed seam this frame
	// (registered immediately after it) and publishes the MPC_AcWeather drivers. It only reads the
	// seam and never touches the weather->lighting overlay, so it sits safely between the two.
	SurfaceResponse = NewObject<UAcSurfaceResponseDomain>(this);
	Domains.Add(SurfaceResponse);
	// #8207: spell strikes on seasonal ground read this frame's spell wake impacts, the season, the streamer,
	// spring petals and the surface response's ground sample, all registered above, and publish brief tuft
	// presses before BiomeDressing writes the motion drivers.
	Domains.Add(NewObject<UAcSpellGroundDomain>(this));
	// ADR 0030 P1B: added static dressing consumes only already-realized world blocks and
	// follows SurfaceResponse in the accepted environment suffix. Until ADR 0028 installs a
	// prepared candidate it is a bounded no-op and owns no artifact discovery or settings.
	Domains.Add(NewObject<UAcBiomeDressingDomain>(this));
	// #9563: counts what the seasonal, building, prop, light and regional owners above stand, so it follows them all.
	Domains.Add(NewObject<UAcPlacedContentDomain>(this));
	// #4719 / #8996: the far terrain reads the streamer's terrain record, this frame's weather fog,
	// and regional ground visibility deferral (updated by BiomeDressing above) so near/far handoffs
	// stay atomic across both approach and retreat.
	Domains.Add(NewObject<UAcFarTerrainDomain>(this));
	// ADR 0031 P2A: dormant water staging follows BiomeDressing and consumes only
	// already-realized exterior landblocks. It creates no component or terrain ownership change.
	Domains.Add(NewObject<UAcWaterDomain>(this));
	// ADR 0025 audio ownership: registers after the environmental presentation suffix, so it reads
	// this frame's UAcObjectMirror (emitter transforms), UAcCameraDomain (listener pose), and the
	// UAcWeatherDomain/UAcSurfaceResponseDomain seam + shelter -- all registered before it -- and
	// still sits before UAcLegacyViewDomain, which will consume its audio readiness (backward-only).
	// The Winter wind mix accepts Lighting's previous-frame night blend for its slow dusk fade.
	Domains.Add(NewObject<UAcAudioDomain>(this));
	// Weather publishes its lighting overlay before lighting composes it with the
	// authoritative client day/night baseline in the same frame (ADR 0015 P7).
	Domains.Add(NewObject<UAcLightingController>(this));
	Domains.Add(NewObject<UAcOverlayComposite>(this));
	// World text consumes the current object and camera pose before Original View draws it.
	Domains.Add(NewObject<UAcMarkerMirror>(this));
	// ADR 0022 P1: consumes the independent final-frame channel and owns the
	// full-screen presentation transaction. It follows the overlay owner so it
	// can make that lower-priority composite yield atomically.
	Domains.Add(NewObject<UAcLegacyViewDomain>(this));
	// ADR 0023: the cursor adapter depends on Original View's mode state and
	// publishes the independent v59 cursor commit to the game-instance authority.
	Domains.Add(NewObject<UAcCursorDomain>(this));
	// The ac.PickDebug display: picks under the cursor like a click would and draws why. It reads only
	// the mirror (above) and the input mode, beside the cursor domain's hover pick.
	Domains.Add(NewObject<UAcPickDebugDomain>(this));
	// The ac.WindDebug overlay reads back the wind parameters weather, vegetation wind and biome
	// dressing (all above) write this frame.
	Domains.Add(NewObject<UAcWindDebugDomain>(this));
	// Reads Original View's mode; the UI model below submits its local toggle requests.
	Domains.Add(NewObject<UAcFrameRateDomain>(this));
	// Phase 7 UI model (ADR 0013 P1): the semantic UI mirror + versioned Blueprint mod API.
	// Reads the UI snapshots/event channels, including player vitals as of API v11.
	Domains.Add(NewObject<UAcUiModel>(this));
	// ADR 0046 P2: the window manager. Every panel-owning domain below presents its panels
	// through it (a backward dependency); it never calls a later-registered domain.
	Domains.Add(NewObject<UAcUiWindowManager>(this));
	// ADR 0046 P5-1: Edit HUD mode. Right after the window manager, whose layout-profile session it opens,
	// so every HUD panel and the menu bar below read this frame's editing state.
	Domains.Add(NewObject<UAcEditHudDomain>(this));
	// Music reads this frame's radar/vitals and presents its audition lab through the manager.
	Domains.Add(NewObject<UAcMusicDomain>(this));
	// F6b: the game's messages centre-screen. Reads the UI model's system lines and presents through
	// the window manager (both above); the Inventory and target mode below post to it.
	Domains.Add(NewObject<UAcNotificationsDomain>(this));
	// ADR 0036: client-authored earned/display titles precede the character-sheet consumer.
	Domains.Add(NewObject<UAcTitleDomain>(this));
	// ADR 0038: authoritative property state also precedes the character-sheet consumer.
	Domains.Add(NewObject<UAcHousingDomain>(this));
	// ADR 0018 P0: client-authored character snapshot and immutable model.
	// It follows the general UI model and precedes every presentation consumer.
	Domains.Add(NewObject<UAcCharacterDomain>(this));
	// Phase 7 vitals UMG panel: presentation-only lifecycle, registered after the model it binds to.
	Domains.Add(NewObject<UAcVitalsDomain>(this));
	// Retail jump charge: presentation-only and driven by the effective held input plus the mirrored
	// player motion style. It follows Input and world-frame acquisition and owns no gameplay state.
	Domains.Add(NewObject<UAcJumpBarDomain>(this));
	// ADR 0017 P0: the inventory model follows the general UI model and precedes the action bar, for the item shortcuts.
	Domains.Add(NewObject<UAcInventoryDomain>(this));
	// #1944: the paper doll's 3D portrait reads the Inventory widget (is the band shown, the turn) and
	// CharacterPresentation's rigs (the copy is dressed through them), so it follows both.
	Domains.Add(NewObject<UAcPaperDollPortraitDomain>(this));
	// ADR 0040: client-authored UST session and ordered local staging consume Inventory.
	Domains.Add(NewObject<UAcCraftingDomain>(this));
	// ADR 0040 (F3): target mode reads Inventory, Crafting's busy state and the cursor domain's world hover. It takes the
	// world's clicks before the subsystem's object commands; the item shortcuts (next) use it through Inventory's UseItem.
	Domains.Add(NewObject<UAcTargetedUseDomain>(this));
	// ADR 0017 P8: the client-authored item shortcut bar consumes the inventory model, so it follows its owner.
	Domains.Add(NewObject<UAcItemShortcutDomain>(this));
	// Phase 7 action bar (ADR 0013 A5): the model's own v35 snapshot, the mutually exclusive container and its spell child.
	Domains.Add(NewObject<UAcActionBarDomain>(this));
	// #9506: after the bars they use: the wheel before what rests while it is open, the cursor after all it makes way for or names.
	Domains.Add(NewObject<UAcGamepadWheelDomain>(this));
	Domains.Add(NewObject<UAcGamepadPlayerDomain>(this));
	Domains.Add(NewObject<UAcGamepadSpellsDomain>(this));
	Domains.Add(NewObject<UAcGamepadCrossDomain>(this));
	Domains.Add(NewObject<UAcGamepadTypingDomain>(this));
	Domains.Add(NewObject<UAcGamepadUseHintDomain>(this));
	// Retail selection indicator: v97's target and the use hint (#10023) on the mirror's actors. The pad's cursor, next, reads it.
	Domains.Add(NewObject<UAcSelectionIndicatorDomain>(this));
	Domains.Add(NewObject<UAcGamepadCursorDomain>(this));
	// Phase 7 radar (ADR 0013 R2): reads UAcUiModel's semantic frame, so it ticks after the model, and before UI mods.
	Domains.Add(NewObject<UAcRadarDomain>(this));
	// #8743: the Remote Arrow reads the radar domain's guidance for this frame, so it ticks after it.
	Domains.Add(NewObject<UAcRemoteArrowDomain>(this));
	// Phase 7 target/selection HUD (ADR 0013 P1): after the UI model it binds to; owns only the widget's lifecycle.
	Domains.Add(NewObject<UAcTargetHudDomain>(this));
	// #8701: the examine preview draws into the target HUD's Details, so it ticks after the domain that creates
	// that widget (and after the object mirror whose actors it captures).
	Domains.Add(NewObject<UAcExaminePreviewDomain>(this));
	// #2341: floating damage and miss numbers read the UI model's combat records, its selection and radar,
	// the camera (first person) and the object mirror's actors, all above; drawn over the selection markers.
	Domains.Add(NewObject<UAcFloatingCombatTextDomain>(this));
	// #8743 Find Target watches the radar's contacts (the UI model) and hands the radar domain its marks and range for
	// the next frame; its alert lines go to Chat, registered next, which shows them this frame.
	Domains.Add(NewObject<UAcFindTargetDomain>(this));
	// Phase 7 Chat owns the ordinary-chat and typed-combat transcripts in one tabbed-window system.
	Domains.Add(NewObject<UAcChatDomain>(this));
	// #5387: Original View's retail UI host places the retail windows the Vitals, Inventory, Radar and Chat domains
	// above handed it this frame, at their retail boxes (a window handed to it later places at once).
	Domains.Add(NewObject<UAcRetailUiDomain>(this));
	// Phase 7 UI mod loader (ADR 0013 P2): instantiates user-content extension widgets that bind
	// to the same versioned UAcUiModel API as the first-party panels. Registered after them so
	// mods layer above the shipped HUD.
	Domains.Add(NewObject<UAcUiModDomain>(this));
	// ADR 0039: native connection/loss/latency state precedes its System-menu consumer.
	Domains.Add(NewObject<UAcLinkStatusDomain>(this));
	// Rynth's panels (RynthLink "ui"): reads the lobby's native session, draws over every window.
	Domains.Add(NewObject<UAcRynthPanelsDomain>(this));
	// Rynth's shapes in the world (RynthLink "draw3d"): after the cameras, so the CAMERA it sends is this frame's.
	Domains.Add(NewObject<UAcRynthWorldDomain>(this));
	// ADR 0034: Social state follows its retained player options, which seed Fellowship creation and invitations.
	Domains.Add(NewObject<UAcSocialDomain>(this));
	Domains.Add(NewObject<UAcRetailSocialDomain>(this));
	// #5954: retail's Options window, another panels-window page; after the Settings domain its tabs write through.
	Domains.Add(NewObject<UAcRetailOptionsDomain>(this));
	// #2902: the server's popups and yes/no questions on the HUD; after Notifications, which a refused answer uses.
	Domains.Add(NewObject<UAcServerDialogDomain>(this));
	// #2903: the barber's window, after the window manager, the character presentation its preview dresses
	// through, and the server dialogs (the barber's "no refund" question comes first).
	Domains.Add(NewObject<UAcBarberDomain>(this));
	// #3019: secure trade, after the Inventory (its model holds the trade, its window is where items come from),
	// Notifications (a refusal outside the window) and the window manager.
	Domains.Add(NewObject<UAcTradeDomain>(this));
	// #3225: the chess board, after the Inventory (the pieces' art resolves through its icon path), Notifications (a
	// line while its window is hidden) and the window manager.
	Domains.Add(NewObject<UAcMiniGameDomain>(this));
	// #3987: the book being read, after Notifications (a line while its window is hidden) and the window manager.
	Domains.Add(NewObject<UAcBookDomain>(this));
	// #4010: inscribing an item, after the Inventory (its model, the appraisal it asks for after a send) and
	// Notifications (a refusal); the Inventory widget reaches it through the Inventory.
	Domains.Add(NewObject<UAcInscriptionDomain>(this));
	// #2340: floating nameplates read the UI model's roster and selection, the object mirror's actors and
	// the Social model's fellows (their health), so they follow the Social domain; drawn in their own band
	// under the selection markers.
	Domains.Add(NewObject<UAcNameplateDomain>(this));
	// #2209: the world tooltip reads the cursor's hover pick, the UI model (selection, radar, appraisal),
	// the Inventory's names and the window manager, and (#2345) the nameplates' estimated effects and their
	// icon rows, all registered above. Only the retail toolbar below reads it (its name query).
	Domains.Add(NewObject<UAcWorldTooltipDomain>(this));
	// #5387: retail's floating toolbar on Original View's retail UI host, from the shortcuts, combat mode, selection,
	// inventory and world-name answers the domains above hold this frame; the host places it as it is handed over.
	Domains.Add(NewObject<UAcRetailToolbarDomain>(this));
	// #5403: retail's environment panel (the loot page) on the host, from the open container the Inventory and the
	// selection the UI model hold this frame.
	Domains.Add(NewObject<UAcRetailEnvPanelDomain>(this));
	// #5403: retail's floating combat panel (spell and combat bars) and power bar on the host, from the action bar,
	// selection and character the domains above hold this frame.
	Domains.Add(NewObject<UAcRetailCombatPanelDomain>(this));
	// ADR 0035: the Magic model consumes the client-authored learned set and
	// ordinary effects after the shared UI/settings foundations.
	Domains.Add(NewObject<UAcMagicDomain>(this));
	// #5403: retail's spellbook page on the host, from the Magic model above and the action bar.
	Domains.Add(NewObject<UAcRetailSpellbookDomain>(this));
	Domains.Add(NewObject<UAcRetailEffectsDomain>(this));
	// #5403: retail's floating examination window on the host, from the appraisals and selection the UI model holds, the
	// Inventory's item detail, the world-name answers and the Magic model's spell names above.
	Domains.Add(NewObject<UAcRetailExaminationDomain>(this));
	// #5403: retail's floating indicators on the host, from the Inventory's burden, the character's vitae, the link status
	// and the mini-game above.
	Domains.Add(NewObject<UAcRetailIndicatorsDomain>(this));
	// #5403: retail's Game Center page (chess) on the host, from the mini-game domain above.
	Domains.Add(NewObject<UAcRetailMiniGameDomain>(this));
	// ADR 0037: retained Contracts state and the shared Contracts/Journal/Page List window.
	Domains.Add(NewObject<UAcJournalDomain>(this));
	// #5403: retail's Quest Journal page on the host, opened by the journal domain's key and hooks above this frame, from
	// the retail UI host's file names above.
	Domains.Add(NewObject<UAcRetailJournalDomain>(this));
	// ADR 0026 P3: the bridge-independent map subsystem owns the pack/model/cache/surface.
	// This narrow adapter only publishes bridge-derived position and remains before the
	// final teleport gate, as required by the domain-order contract.
	Domains.Add(NewObject<UAcMapDomain>(this));
	// #9476: the look records read the lobby's native session and the map's place names, which the map domain fed.
	Domains.Add(NewObject<UAcCharacterLookDomain>(this));
	// #5403: retail's World page on the host, opened by the map domain's key and hooks above this frame, from the
	// housing model, the legacy view and the retail UI host above.
	Domains.Add(NewObject<UAcRetailMapDomain>(this));
	// ADR 0046 P4-7 (#2225): the menu bar toggles windows through their owners' hooks (every window
	// domain above, the Map last) and reads the character's skill credits, so it follows them all.
	Domains.Add(NewObject<UAcMenuBarDomain>(this));
	// Portal-space load handshake (ADR 0012 P1): registered at the end (only what reads its hold follows) so it can
	// query the world streamer's realized-landblock state (backward dependency). It reads the AcTeleport channel,
	// holds a camera fade during the transition, and publishes ue_ready when the destination has streamed.
	Domains.Add(PortalGate = NewObject<UAcTeleportGate>(this));
	// #9506: the controls picture of a gamepad's first use waits for the gate to show the world.
	Domains.Add(NewObject<UAcGamepadControlsDomain>(this));
	// After the object mirror, the UI model, the target frame and the teleport gate, all of which it reads.
	Domains.Add(NewObject<UAcGamepadLockOnDomain>(this));
	// #9506: the pad's vibration reads the gate too, and the UI model's hits and vitals and the character's level.
	Domains.Add(NewObject<UAcGamepadVibrationDomain>(this));
	// #2400: the low-health warning reads the UI model's vitals, the legacy view's mode and the teleport
	// gate's hold this frame, so it follows the gate; it only draws (its own band, under the world overlays).
	Domains.Add(NewObject<UAcLowHealthWarningDomain>(this));
	// #8437: Status-only unfocused hibernation registers last (ADR 0010) so every domain it reads
	// (lobby, legacy view, teleport gate, character, UI model, presentation frame, link status, chat)
	// has already ticked this frame.
	Domains.Add(NewObject<UAcStatusOnlyDomain>(this));
	PresentationFrame = GetDomain<UAcPresentationFrameDomain>();
	Mirror = GetDomain<UAcObjectMirror>();
	CharacterPresentation = GetDomain<UAcCharacterPresentationDomain>();
	Streamer = GetDomain<UAcWorldStreamer>();
	const bool bProfile = CVarDomainProfile.GetValueOnGameThread() != 0;
	const double MinMs = bProfile ? FMath::Max(0.0, static_cast<double>(CVarDomainProfileMinMs.GetValueOnGameThread())) : 5.0;
	FString ProfileLine;
	double TotalMs = 0.0;
	for (UAcDomain* D : Domains)
	{
		const double T0 = FPlatformTime::Seconds();
		D->Initialize(*this);
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		TotalMs += Ms;
		if (Ms >= MinMs)
		{
			ProfileLine += FString::Printf(TEXT(" | %s %.1fms"), *D->GetClass()->GetName(), Ms);
		}
	}
	UE_LOG(LogAcBridge, Log, TEXT("[domain-prof] init %.1fms%s"), TotalMs, *ProfileLine);
#if WITH_EDITOR
	if (const UWorld* World = GetWorld(); World && World->IsPlayInEditor())
	{
		PrePieEndedHandle = FEditorDelegates::PrePIEEnded.AddUObject(
			this, &UAcBridgeSubsystem::HandlePrePieEnded);
	}
#endif
}

#if WITH_EDITOR
void UAcBridgeSubsystem::HandlePrePieEnded(bool /*bIsSimulating*/)
{
	FAcPresentationAssetLoad::CancelAllActive();
	if (Streamer)
	{
		Streamer->CancelPendingLoadsForTeardown();
	}
	if (UAcBiomeDressingDomain* Biome = GetDomain<UAcBiomeDressingDomain>())
	{
		Biome->CancelPendingLoadsForTeardown();
	}
}
#endif

void UAcBridgeSubsystem::Deinitialize()
{
	if (bWorldPresentationHibernated)
	{
		SetWorldPresentationHibernated(false);
	}
	SetSyncLoadLogging(false);
#if WITH_EDITOR
	if (PrePieEndedHandle.IsValid())
	{
		FEditorDelegates::PrePIEEnded.Remove(PrePieEndedHandle);
		PrePieEndedHandle.Reset();
	}
#endif
	// #3514: a drag cannot outlive the world it drags in. Cancel it first, while every domain and widget
	// its cancellation calls back into is still up.
	if (const UWorld* World = GetWorld())
	{
		UAcUiWindowManager::CancelDragInWorld(*World);
	}
	const bool bProfile = CVarDomainProfile.GetValueOnGameThread() != 0;
	const double MinMs = bProfile ? FMath::Max(0.0, static_cast<double>(CVarDomainProfileMinMs.GetValueOnGameThread())) : 5.0;
	FString ProfileLine;
	double TotalMs = 0.0;
	// Deinitialize the domains in REVERSE registration order (dependents before dependencies).
	for (int32 i = Domains.Num() - 1; i >= 0; --i)
	{
		if (Domains[i] != nullptr)
		{
			const double T0 = FPlatformTime::Seconds();
			Domains[i]->Deinitialize();
			const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
			TotalMs += Ms;
			if (Ms >= MinMs)
			{
				ProfileLine += FString::Printf(TEXT(" | %s %.1fms"), *Domains[i]->GetClass()->GetName(), Ms);
			}
		}
	}
	UE_LOG(LogAcBridge, Log, TEXT("[domain-prof] deinit %.1fms%s"), TotalMs, *ProfileLine);
	// (The terrain_control.bin handle close moved to UAcWorldStreamer::Deinitialize, called in
	// the reverse loop above -- ADR 0010 P5. On main it closed here, between the domain loop
	// and DestroyAllMirrored; nothing in between reads it, and the actor teardown below never
	// touches the handle, so the earlier close is equivalent.)
	DestroyAllMirrored();
	if (Input)
	{
		Input->Shutdown();
		Input = nullptr;
	}
	delete Reader;
	Reader = nullptr;
	delete HibernateRenderer;
	HibernateRenderer = nullptr;
	RuntimeContentCache = nullptr;
	AssetLibrary = nullptr;
	Lobby = nullptr;
	PortalGate = nullptr;
	SurfaceResponse = nullptr;
	Super::Deinitialize();
}

bool UAcBridgeSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}
	// A standalone game (-game, packaged) first makes a placeholder world in a /Temp/ package
	// (UGameInstance::InitializeStandalone) and replaces it with the startup map moments later.
	// Building every domain for it doubled the startup work, seconds without a message pump on a
	// cold cache (#6604), all of it thrown away at LoadMap. A real map always comes from a package,
	// and the editor's own test worlds (GIsEditor) are left alone.
	const UWorld* World = Cast<UWorld>(Outer);
	return GIsEditor || !World || !FPackageName::IsTempPackage(World->GetPackage()->GetName());
}

bool UAcBridgeSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UAcBridgeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UAcBridgeSubsystem, STATGROUP_Tickables);
}

void UAcBridgeSubsystem::DestroyAllMirrored()
{
	// Every domain reaps its own actors (ADR 0010 OnBridgeLost), in registration order: the
	// object mirror's actors + all the per-object state keyed on them (P6; pre-extraction
	// destroyed inline right here, FIRST -- registration order preserves that), the world
	// streamer's terrain/scene/scenery/envcell actor sets (P5), and the D3DService world
	// markers (ADR 0008 B2c), which anchor to the mirrored actors the mirror just destroyed --
	// all share the same lifecycle (stall / out-of-world / Deinitialize).
	const bool bProfile = CVarDomainProfile.GetValueOnGameThread() != 0;
	const double MinMs = static_cast<double>(CVarDomainProfileMinMs.GetValueOnGameThread());
	FString ProfileLine;
	double TotalMs = 0.0;
	for (UAcDomain* D : Domains)
	{
		if (D == nullptr)
		{
			continue;
		}
		const double T0 = bProfile ? FPlatformTime::Seconds() : 0.0;
		D->OnBridgeLost();
		if (bProfile)
		{
			const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
			TotalMs += Ms;
			if (Ms >= MinMs)
			{
				ProfileLine += FString::Printf(TEXT(" | %s %.1fms"), *D->GetClass()->GetName(), Ms);
			}
		}
	}
	if (UAcObjectMirror* ObjectMirrorDomain = GetDomain<UAcObjectMirror>())
	{
		ObjectMirrorDomain->FinalizeActorRetires(0, true);
	}
	if (bProfile)
	{
		UE_LOG(LogAcBridge, Log, TEXT("[domain-prof] teardown %.1fms%s"), TotalMs, *ProfileLine);
	}
	// The writer instance identity is intentionally NOT cleared here: DestroyAllMirrored also runs
	// on the ordinary out-of-world (char-select) transition, which stays on the SAME connection, so
	// the identity must survive to the next in-world frame. A genuine writer loss re-establishes it
	// at the next connect (a real reconnect always re-captures), so no stale identity persists. (#1442)
}

// Build the per-tick context and hand it to every registered domain in registration order
// (ADR 0010). Called once per Tick: from the in-world path (bInWorld=true), and from the
// stall-detection / out-of-world early returns (bInWorld=false) so domains that must track
// their channel on every published frame (the overlay composite) keep running there, while
// world-mirroring domains guard on Ctx.bInWorld and no-op.
void UAcBridgeSubsystem::DispatchDomains(const AcBridgeFrame* Frame, UWorld* World,
	float DeltaTime, bool bInWorld)
{
	FAcFrameContextV2 Ctx;
	Ctx.Frame = Frame;
	// Both readers fill every paired frame: the native one since #5673, #5708 and #5715.
	Ctx.AnimationParts = reinterpret_cast<const AcAnimationPartFrame*>(AnimationPartBuffer.GetData());
	Ctx.Translucency = reinterpret_cast<const AcTranslucencyFrame*>(TranslucencyBuffer.GetData());
	Ctx.Attachments = reinterpret_cast<const AcAttachmentFrame*>(AttachmentBuffer.GetData());
	Ctx.Reader = Reader;
	if (Reader) { Reader->GetBridgeEpoch(Ctx.BridgeEpoch); }
	Ctx.PlayerGuid = Frame->header.player_object_id;
	Ctx.World = World;
	Ctx.DeltaTime = DeltaTime;
	Ctx.PresentationNowSeconds = FPlatformTime::Seconds();
	Ctx.CharacterInterpolationDelaySeconds = UAcObjectMirror::GetCharacterInterpolationDelaySeconds();
	Ctx.LocalPlayerSmoothingDelaySeconds = UAcObjectMirror::GetLocalPlayerSmoothingDelaySeconds(World);
	Ctx.bInWorld = bInWorld;
	Ctx.PresentationProvider.Provider = PresentationFrame;
	const bool bProfile = CVarDomainProfile.GetValueOnGameThread() != 0;
	if (!bProfile && DomainProfileDispatches > 0)
	{
		LogDomainProfileSummary();
	}
	SetSyncLoadLogging(bProfile);
	const double MinMs = static_cast<double>(CVarDomainProfileMinMs.GetValueOnGameThread());
	const bool bTickLine = bProfile && MinMs >= 0.0;
	// The scene waits for the teardown of the world just left (HandleOutOfWorldFrame).
	const FAcFrameContextV2* SceneCtx = nullptr;
	if (CharacterScene && (bInWorld || bOutOfWorldTornDown))
	{
		bool bSceneReleased = false;
		SceneCtx = CharacterScene->BeginFrame(Ctx, bSceneReleased);
		for (UAcDomain* D : Domains)
		{
			if (bSceneReleased && D && D->DrawsCharacterScene())
			{
				D->OnBridgeLost();
			}
		}
	}
	FString ProfileLine;
	double TotalMs = 0.0;
	for (UAcDomain* D : Domains)
	{
		if (D == RuntimeContentCache || D == RuntimeSkeletalCache ||
			D == RuntimeEnvCellCache || D == RuntimeParticleCache ||
			D == RuntimeSpellIconCache || D == RuntimeItemIconCache ||
			D == RuntimeCelestialArtCache || D == AssetLibrary || D == Lobby)
		{
			continue;
		}
		if (bWorldPresentationHibernated && D->IsWorldPresentationDomain())
		{
			continue;
		}
		const FAcFrameContextV2& DomainCtx = SceneCtx && D->DrawsCharacterScene() ? *SceneCtx : Ctx;
		// Each domain's tick as its own scope in an Insights CPU trace (free when the channel is off).
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(D->GetClass()->GetFName());
		if (!bProfile)
		{
			D->TickDomain(DomainCtx, DeltaTime);
			continue;
		}
		const double T0 = FPlatformTime::Seconds();
		ProfiledDomain = D->GetClass()->GetFName();
		D->TickDomain(DomainCtx, DeltaTime);
		ProfiledDomain = NAME_None;
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		TotalMs += Ms;
		DomainProfileTotalsMs.FindOrAdd(D->GetClass()->GetFName()) += Ms;
		if (bTickLine && Ms >= MinMs)
		{
			ProfileLine += FString::Printf(TEXT(" | %s %.1fms"), *D->GetClass()->GetName(), Ms);
		}
	}
	if (SceneCtx)
	{
		CharacterScene->EndFrame(*World);
	}
	if (bProfile)
	{
		DomainProfileDispatchTotalMs += TotalMs;
		++DomainProfileDispatches;
		if (bTickLine)
		{
			UE_LOG(LogAcBridge, Log, TEXT("[domain-prof] dispatch %.1fms%s"), TotalMs, *ProfileLine);
		}
	}
}

void UAcBridgeSubsystem::SetSyncLoadLogging(bool bEnable)
{
	if (bEnable == SyncLoadLogHandle.IsValid())
	{
		return;
	}
	if (!bEnable)
	{
		FCoreDelegates::OnSyncLoadPackage.Remove(SyncLoadLogHandle);
		SyncLoadLogHandle.Reset();
		return;
	}
	SyncLoadLogHandle = FCoreDelegates::OnSyncLoadPackage.AddWeakLambda(this, [this](const FString& PackageName)
	{
		if (IsInGameThread())
		{
			UE_LOG(LogAcBridge, Log, TEXT("[domain-prof] sync load in %s: %s"),
				ProfiledDomain.IsNone() ? TEXT("(outside a domain)") : *ProfiledDomain.ToString(), *PackageName);
		}
	});
}

void UAcBridgeSubsystem::LogDomainProfileSummary()
{
	// A domain that ticked in only some dispatches is averaged over all of them, as its cost per frame.
	const double Count = static_cast<double>(FMath::Max(DomainProfileDispatches, 1));
	DomainProfileTotalsMs.ValueSort([](double Left, double Right) { return Left > Right; });
	FString Line;
	for (const TPair<FName, double>& Entry : DomainProfileTotalsMs)
	{
		Line += FString::Printf(TEXT(" | %s %.3f"), *Entry.Key.ToString(), Entry.Value / Count);
	}
	UE_LOG(LogAcBridge, Log, TEXT("[domain-prof] mean over %d dispatches (ms): dispatch %.3f%s"), DomainProfileDispatches,
		DomainProfileDispatchTotalMs / Count, *Line);
	DomainProfileTotalsMs.Reset();
	DomainProfileDispatchTotalMs = 0.0;
	DomainProfileDispatches = 0;
}

namespace
{
	// Stamps the end of a bridge tick on every return path out of Tick (see NoteTickGap).
	struct FAcBridgeTickExitStamp
	{
		double& Seconds;
		uint64& EngineFrame;
		~FAcBridgeTickExitStamp()
		{
			Seconds = FPlatformTime::Seconds();
			EngineFrame = GFrameCounter;
		}
	};

	// Per-phase attribution of the bridge tick OUTSIDE DispatchDomains (issue #1268). The engine
	// reports the whole subsystem tick as one Tickables entry, and [domain-prof] covers only the
	// dispatch loop, so the input write-back, frame read, origin rebase and post-dispatch tail were
	// invisible. Free when ac.domains.Profile is off (FScopedMs reads no clock). The line is
	// printed from the destructor so every early return out of Tick still reports what it spent.
	struct FAcBridgeTickProfile
	{
		const bool bEnabled;
		const double Start;
		double InputMs = 0.0, ProvidersMs = 0.0, ReadMs = 0.0, RebaseMs = 0.0, DispatchMs = 0.0,
			PostMs = 0.0;
		explicit FAcBridgeTickProfile(bool bInEnabled)
			: bEnabled(bInEnabled), Start(bInEnabled ? FPlatformTime::Seconds() : 0.0)
		{
		}
		~FAcBridgeTickProfile()
		{
			if (!bEnabled)
			{
				return;
			}
			const double TotalMs = (FPlatformTime::Seconds() - Start) * 1000.0;
			UE_LOG(LogAcBridge, Log,
				TEXT("[tick-prof] total %.2fms | input %.2f | providers %.2f | read %.2f | rebase %.2f "
					 "| dispatch %.2f | post %.2f | other %.2f"),
				TotalMs, InputMs, ProvidersMs, ReadMs, RebaseMs, DispatchMs, PostMs,
				TotalMs - InputMs - ProvidersMs - ReadMs - RebaseMs - DispatchMs - PostMs);
		}
	};
}

void UAcBridgeSubsystem::HandleStalledWriter(AcBridgeFrame* Frame, UWorld* World, float DeltaTime,
	uint32 ObservedBridgeEpoch, double Now, bool bTickProfile, double& DispatchMsAccum)
{
	// frame_index has not advanced for WriterStallTimeoutSeconds. That is NOT proof the writer
	// died. Under GPU contention (#1413) the client's single thread is blocked in EndScene for
	// hundreds of ms per frame, so its publish cadence collapses while the process, its section,
	// and its data stay valid (#1442). Grading "slow" as "gone" disconnects a healthy producer
	// and -- worse -- respawns every mirrored actor on recovery. Test writer LIVENESS, not
	// frames-per-second: while the client process is still alive, hold the connection and the
	// mirrored world and wait for the next slow frame. Only a writer whose process is actually
	// gone is torn down, which still fails fast on a genuine crash. (This does not rescue a
	// client whose whole message loop is wedged and never advances again -- the world simply
	// holds, which is what a paused producer looks like -- but it stops treating a merely
	// starved one as dead.)
	// The domains do not tick while the writer is held, so the link status' 5 s staleness rule
	// runs here too: a frozen client must not leave the HUD dot or the System Menu line green
	// (ADR 0039, #2219).
	if (UAcLinkStatusDomain* LinkStatus = GetLinkStatusDomain())
	{
		LinkStatus->ExpireIfStale(Now);
	}
	uint32 StalledWriterPid = 0u;
	const bool bHaveWriterPid = Reader->GetWriterPid(StalledWriterPid) && StalledWriterPid != 0u;
	// Probe the writer's OS process at most a few times a second while stalled -- OpenProcess +
	// GetProcessTimes on every tick would be wasteful, and a held mirror can tolerate a fraction
	// of a second of extra latency before it notices a genuine death. Between probes, keep holding
	// (the writer was alive at the last probe).
	if (Now < NextWriterLivenessProbeSeconds)
	{
		return;
	}
	NextWriterLivenessProbeSeconds = Now + 0.5;
	// Hold only if the SAME process instance we were mirroring is still alive: a matching,
	// nonzero start token. A dead pid (token 0) or a reused pid (token changed) is a real loss.
	const uint64 StalledStartToken = bHaveWriterPid ? QueryWriterStartToken(StalledWriterPid) : 0u;
	if (AcBridge_ShouldHoldStarvedWriter(bHaveWriterPid, MirroredWriterStartToken, StalledStartToken))
	{
		if (Now >= NextWriterStarvedLogSeconds)
		{
			NextWriterStarvedLogSeconds = Now + 2.0;
			UE_LOG(LogAcBridge, Warning, TEXT("writer starved: no new frame for %.1fs at frame %llu, but client pid %u is alive (GPU contention?); holding the mirror rather than disconnecting"),
				Now - LastFrameAdvanceSeconds, static_cast<unsigned long long>(LastFrameIndex), StalledWriterPid);
		}
		return; // hold: keep the mapping and the mirrored world; no disconnect, no respawn
	}
	// The process is actually gone (or its pid could not be read): a genuine writer loss. Tear
	// down exactly as before this fix -- dispatch a final bInWorld=false tick, quarantine the
	// stalled producer, close the reader, and reap the mirrored actors. Reaping runs with the
	// reader CLOSED so each domain's OnBridgeLost sees the disconnected state it keys its reset on
	// (e.g. the audio ring baseline); a genuine death always reconnects to a new writer instance,
	// so a full rebuild there is correct.
	UE_LOG(LogAcBridge, Warning, TEXT("writer gone at frame %llu (pid %u not running); disconnecting, clearing %d actors"),
		static_cast<unsigned long long>(LastFrameIndex), StalledWriterPid, Mirror->GetMirroredActorCount());
	if (SurfaceResponse) SurfaceResponse->OnBridgeDisconnected();
	// Pre-extraction the overlay composite updated before this liveness check ran; keep
	// dispatching (bInWorld=false) so it still sees this tick, BEFORE the reader closes.
	{
		AcDomainProfile::FScopedMs Scope(bTickProfile, DispatchMsAccum);
		DispatchDomains(Frame, World, DeltaTime, /*bInWorld=*/false);
	}
	if (Input) Input->SynchronizeBridgeEpoch(0u);
	QuarantinedWriterPid = StalledWriterPid;
	QuarantinedBridgeEpoch = ObservedBridgeEpoch;
	QuarantinedFrameIndex = LastFrameIndex;
	// The coherent stalled frame is sufficient to quarantine even if one of the optional
	// producer-identity reads is unavailable.
	bWriterQuarantined = true;
	Reader->Close();
	bLastFrameInWorld = false;
	if (bWorldPresentationHibernated)
	{
		SetWorldPresentationHibernated(false);
	}
	DestroyAllMirrored();
}

void UAcBridgeSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

#if WITH_EDITOR
	// Once StopPIE has been requested, EndPlayMap runs at the end of this frame; skip spawning
	// new streamed actors or queueing fresh async loads into a PIE world that is ending (#7359).
	if (const UWorld* TickWorld = GetWorld(); TickWorld && TickWorld->IsPlayInEditor() &&
		GEditor && GEditor->ShouldEndPlayMap())
	{
		return;
	}
#endif

	NoteTickGap();
	FAcBridgeTickExitStamp TickExitStamp{LastTickSeconds, LastTickEngineFrame};
	const bool bTickProfile = CVarDomainProfile.GetValueOnGameThread() != 0;
	FAcBridgeTickProfile TickProfile(bTickProfile);

	// Input write-back runs independent of the read path (its own RW mapping), so it
	// keeps publishing even on frames where ReadFrame can't settle.
	if (Input)
	{
		AcDomainProfile::FScopedMs Scope(bTickProfile, TickProfile.InputMs);
		Input->SetWorld(GetWorld());
		// A Decal plugin's posted keys join this tick's movement, not the next frame's (#9102).
		if (UAcOverlayComposite* Overlay = GetDomain<UAcOverlayComposite>(); Overlay)
		{
			Overlay->ReadNativeDecalInput();
		}
		Input->Tick();
	}

	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcTick_Providers); TickProviderPrefix(DeltaTime, bTickProfile, TickProfile.ProvidersMs); }

	AcBridgeFrame* Frame = reinterpret_cast<AcBridgeFrame*>(FrameBuffer.GetData());
	if (Reader == nullptr || !TryReadFrame(Frame, bTickProfile, TickProfile.ReadMs))
	{
		// No frame dispatches no domain; the lobby's main theme plays all the same (#7208).
		if (UAcMusicDomain* Music = GetDomain<UAcMusicDomain>())
		{
			Music->TickWithoutFrame(GetWorld(), DeltaTime);
		}
		return;
	}
	if (PortalGate) { PortalGate->DropWorldLeft(*Frame); }
	uint32 ObservedBridgeEpoch = 0u;
	Reader->GetBridgeEpoch(ObservedBridgeEpoch);
	if (Input) Input->SynchronizeBridgeEpoch(ObservedBridgeEpoch);
	LastPublishedObjectCount = Frame->header.object_count;
	LastPublishedPlayerId = Frame->header.player_object_id;
	bLastFrameInWorld = (Frame->header.flags & AC_FRAME_IN_WORLD) != 0;

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	// Writer liveness: a mapped view of a dead writer's section keeps returning the
	// last frame forever (IsConnected can't tell). If frame_index stops advancing,
	// treat the writer as gone, drop the mapping, and reconnect on a later tick.
	// (At char-select the bridge still advances frame_index with 0 objects, so this
	// only fires on a real crash/freeze, not on leaving the world.)
	const double Now = FPlatformTime::Seconds();
	if (Frame->header.frame_index != LastFrameIndex)
	{
		LastFrameIndex = Frame->header.frame_index;
		LastFrameAdvanceSeconds = Now;
	}
	else if (Now - LastFrameAdvanceSeconds > WriterStallTimeoutSeconds)
	{
		// frame_index has gone idle past the stall timeout: hold a still-alive (starved)
		// writer, or tear down a genuinely gone one (preserving actors for reattach). (#1442)
		HandleStalledWriter(Frame, World, DeltaTime, ObservedBridgeEpoch, Now, bTickProfile,
			TickProfile.DispatchMs);
		return;
	}

	// Out-of-world (char-select / loading): the bridge keeps publishing frames so
	// the liveness check above still runs, but there's nothing to mirror. Clear any
	// actors left over from the last in-world frame and wait for the next login.
	// Domains still dispatch (bInWorld=false): the overlay composite tracked the Decal
	// channel at char-select pre-extraction (it ran before this gate).
	if ((Frame->header.flags & AC_FRAME_IN_WORLD) == 0)
	{
		HandleOutOfWorldFrame(Frame, World, DeltaTime, bTickProfile, TickProfile.DispatchMs);
		return;
	}

	// (The writer instance identity used by the stall path is captured once per connection in the
	// reconnect block above, not per frame, so there is no capture here.)

	// World-origin rebasing (shadow fix): re-center the render origin on the VIEW before placing
	// anything this frame -- the follow camera below AND every dispatched domain (object mirror,
	// world streamer, marker mirror) place through AcUtil::AcWorldToUe(), which subtracts the current
	// origin. CSM shadow-map precision fails ~20km+ from the origin and AC world coords reach
	// ~32-49km, so SetNewWorldOrigin shifts all existing actors while shrinking the numeric coords
	// near the camera. Anchored on the header camera (independent of the pre-scan below).
	// Only rebase on a VALID camera read: mode==0 / cell_id==0 means the bridge couldn't read
	// SmartBox this frame (a transient miss WHILE in-world -- the same guard the follow camera uses).
	// Without it, that transient collapses the anchor to landblock (0,0)+~0, which (once the origin
	// has rebased far out) exceeds the threshold and fires a spurious SetNewWorldOrigin(0,0,0),
	// yanking the whole world ~32km for a frame. Skipping simply holds the origin until the next read.
	if (!bWorldPresentationHibernated)
	{
		AcDomainProfile::FScopedMs Scope(bTickProfile, TickProfile.RebaseMs);
		RebaseForFrame(*Frame);
	}

	// Domain dispatch (ADR 0010): hand the validated frame copy to every registered domain, in
	// registration order -- with P6 the decomposition is complete (assets, mirror, streamer,
	// lighting, overlay, markers). The object mirror ran inline right here pre-extraction,
	// before streaming; registration order preserves that (mirror before streamer).
	// UAcCameraDomain runs after streaming and before marker mirroring: collision sees geometry
	// spawned this tick, while ORIENT_CAMERA markers consume the updated camera pose. The
	// stall-detection and out-of-world
	// early returns above dispatch too (bInWorld=false) so the overlay keeps tracking the Decal
	// channel there, as it did pre-extraction (the mirror, streamer, lighting, and markers
	// guard on Ctx.bInWorld and no-op).
	{
		AcDomainProfile::FScopedMs Scope(bTickProfile, TickProfile.DispatchMs);
		DispatchDomains(Frame, World, DeltaTime, /*bInWorld=*/true);
	}
	if (bWorldPresentationHibernated && HibernateRenderer)
	{
		HibernateRenderer->Tick(World);
	}
	bOutOfWorldTornDown = false;
	AcDomainProfile::FScopedMs PostScope(bTickProfile, TickProfile.PostMs);
	LogPeriodicStatus(Frame);
	if (!bWorldPresentationHibernated)
	{
		PublishLatchedObjectCommands(Frame);
	}
	TickDevScreenshot(Now);
}

void UAcBridgeSubsystem::TickProviderPrefix(float DeltaTime, bool bTickProfile, double& OutProvidersMs)
{
	const FAcAheadAllowance::FSpend Spend;
	// Archive preparation and the asset participant are presentation providers, not bridge
	// consumers. Pump this ordered prefix exactly once per UE frame so work can complete while
	// the client is starting, disconnected, or intentionally absent in a packaged smoke.
	FAcFrameContextV2 ProviderCtx;
	ProviderCtx.Reader = Reader;
	if (Reader) { Reader->GetBridgeEpoch(ProviderCtx.BridgeEpoch); }
	ProviderCtx.World = GetWorld();
	ProviderCtx.DeltaTime = DeltaTime;
	ProviderCtx.bStreamsCovered = CharacterScene && CharacterScene->IsBuildingCovered();
	// The provider prefix runs before the reader gate, so it is outside DispatchDomains'
	// accounting -- time it on the same switch or it stays invisible. Timed unconditionally into
	// locals (two clock reads are unmeasurable beside a domain tick), so each tick call appears once.
	const double ProviderT0 = FPlatformTime::Seconds();
	if (RuntimeContentCache) { RuntimeContentCache->TickDomain(ProviderCtx, DeltaTime); }
	const double ProviderT1 = FPlatformTime::Seconds();
	// ADR 0033 P3: the runtime-skeletal cache is a provider too -- pump it in the same
	// bridge-independent prefix so its worker prepares and game-thread commits complete while
	// the client is absent (the packaged skeletal route proof depends on this).
	if (RuntimeSkeletalCache) { RuntimeSkeletalCache->TickDomain(ProviderCtx, DeltaTime); }
	if (RuntimeEnvCellCache) { RuntimeEnvCellCache->TickDomain(ProviderCtx, DeltaTime); }
	if (RuntimeParticleCache) { RuntimeParticleCache->TickDomain(ProviderCtx, DeltaTime); }
	if (RuntimeSpellIconCache) { RuntimeSpellIconCache->TickDomain(ProviderCtx, DeltaTime); }
	if (RuntimeItemIconCache) { RuntimeItemIconCache->TickDomain(ProviderCtx, DeltaTime); }
	if (RuntimeCelestialArtCache) { RuntimeCelestialArtCache->TickDomain(ProviderCtx, DeltaTime); } // #1437 moon disc corpus
	const double ProviderT1b = FPlatformTime::Seconds();
	if (AssetLibrary) { AssetLibrary->TickDomain(ProviderCtx, DeltaTime); }
	// ADR 0054: before the reader's connect below, so a READY's account scope is set before the bridge maps.
	if (Lobby) { Lobby->TickDomain(ProviderCtx, DeltaTime); }
	const double ProviderT2 = FPlatformTime::Seconds();
	OutProvidersMs = (ProviderT2 - ProviderT0) * 1000.0;
	if (bTickProfile)
	{
		UE_LOG(LogAcBridge, Log,
			TEXT("[domain-prof] providers: RuntimeContentCache %.1fms | RuntimeSkeletalCache %.1fms "
				 "| AssetLibrary %.1fms"),
			(ProviderT1 - ProviderT0) * 1000.0, (ProviderT1b - ProviderT1) * 1000.0,
			(ProviderT2 - ProviderT1b) * 1000.0);
	}
}

bool UAcBridgeSubsystem::TryConnectReader(AcBridgeFrame* Frame, bool bTickProfile, double& ReadMsAccum)
{
	// ADR 0054: in lobby mode the section is the login's only after its READY (a stale section stays shut).
	if (Lobby && !Lobby->AllowsBridgeConnect())
	{
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now < NextOpenAttemptSeconds)
	{
		return false;
	}
	NextOpenAttemptSeconds = Now + 1.0; // retry connecting at ~1 Hz
	if (!Reader->EnsureOpen())
	{
		return false;
	}
	// Contract guard BEFORE touching any frame data: a client cooked against an
	// older protocol reading a newer bridge's section (or vice versa) decodes the
	// struct layout wrong and renders a silent black screen -- make the cause loud
	// instead. ReadFrame also gates on this, but silently (it can't tell "writer
	// not initialized yet" from "wrong build").
	uint32 SharedMagic = 0, SharedVersion = 0;
	if (!Reader->GetControl(SharedMagic, SharedVersion) ||
		SharedMagic != AC_BRIDGE_MAGIC || SharedVersion != AC_BRIDGE_PROTOCOL_VERSION)
	{
		// A just-created section is zero-filled until the bridge stamps the control
		// block; that's a startup race, not a contract mismatch -- retry quietly.
		const bool bUninitialized = (SharedMagic == 0 && SharedVersion == 0);
		Reader->Close(); // drop the mapping; reopen (a possibly replaced section) on retry
		if (bUninitialized)
		{
			return false; // normal ~1 Hz reconnect cadence
		}
		// Recheck every 5s: recovery needs the stale bridge REPLACED (a new section
		// under the same name), not time -- until then this just re-arms the banner.
		NextOpenAttemptSeconds = Now + 5.0;
		const FString Msg = (SharedMagic != AC_BRIDGE_MAGIC)
			? FString::Printf(TEXT("AC bridge shared memory has bad magic 0x%08X (expected 0x%08X) -- not an AC1Bridge section?"),
				SharedMagic, AC_BRIDGE_MAGIC)
			: FString::Printf(TEXT("bridge protocol mismatch: this client is built for v%u, shared memory is v%u -- rebuild/recook the client (or re-inject a matching acbridge.dll)"),
				AC_BRIDGE_PROTOCOL_VERSION, SharedVersion);
		// Log once per distinct observed (magic, version) so the 5s recheck doesn't
		// spam the log; the on-screen message re-arms every recheck so it stays visible.
		const uint64 MismatchKey = (static_cast<uint64>(SharedMagic) << 32) | SharedVersion;
		if (MismatchKey != LastMismatchLoggedKey)
		{
			LastMismatchLoggedKey = MismatchKey;
			UE_LOG(LogAcBridge, Error, TEXT("%s"), *Msg);
		}
		if (GEngine != nullptr)
		{
			GEngine->AddOnScreenDebugMessage(/*Key=*/0x0AC1B01D, /*TimeToDisplay=*/6.0f,
				FColor::Red, Msg);
		}
		return false; // do NOT read/mirror with a mismatched layout
	}
	// A named section can remain alive after its writer exits because this process
	// still held a mapped view. Do not accept the exact producer/frame that just
	// tripped the stall gate: doing so replays stale rain/snow for three seconds,
	// disconnects again, and loops forever. A new pid/bridge epoch, or an advancing
	// frame from a recovered writer, releases the quarantine.
	if (bWriterQuarantined)
	{
		uint32 CandidateWriterPid = 0u;
		uint32 CandidateBridgeEpoch = 0u;
		Reader->GetWriterPid(CandidateWriterPid);
		Reader->GetBridgeEpoch(CandidateBridgeEpoch);
		// Zero means the identity field could not be read. That uncertainty must not
		// release a stale producer: require either a definitely changed known identity
		// or an advancing coherent frame.
		const bool bKnownIdentityChanged =
			(QuarantinedWriterPid != 0u && CandidateWriterPid != 0u &&
				CandidateWriterPid != QuarantinedWriterPid) ||
			(QuarantinedBridgeEpoch != 0u && CandidateBridgeEpoch != 0u &&
				CandidateBridgeEpoch != QuarantinedBridgeEpoch);
		if (!bKnownIdentityChanged)
		{
			bool bQuarantineRead = false;
			{
				AcDomainProfile::FScopedMs Scope(bTickProfile, ReadMsAccum);
				bQuarantineRead = Reader->ReadFrame(*Frame, reinterpret_cast<AcAnimationPartFrame*>(AnimationPartBuffer.GetData()),
				reinterpret_cast<AcTranslucencyFrame*>(TranslucencyBuffer.GetData()),
				reinterpret_cast<AcAttachmentFrame*>(AttachmentBuffer.GetData()), &FrameBufferPalettes);
			}
			if (!bQuarantineRead || Frame->header.frame_index == QuarantinedFrameIndex)
			{
				Reader->Close();
				return false;
			}
		}
		bWriterQuarantined = false;
		QuarantinedWriterPid = 0u;
		QuarantinedBridgeEpoch = 0u;
		QuarantinedFrameIndex = 0u;
	}
	UE_LOG(LogAcBridge, Log, TEXT("connected to shared memory %s (protocol v%u)"),
		*Reader->OpenedName(), SharedVersion);
	// Establish the writer instance identity for this connection up front -- once, here at
	// connect (~1 Hz), before any frame is mirrored -- so the stall path can always tell a
	// starved-but-live writer from a dead or reused-pid one without a per-frame capture race.
	// A reconnect always re-captures (a genuine loss reconnects to a new writer); if the OS
	// query fails here the token stays 0 and a stall simply falls back to the old disconnect
	// behavior for this connection. (#1442)
	MirroredWriterPid = 0u; // GetWriterPid leaves it untouched on failure; do not keep a stale pid
	Reader->GetWriterPid(MirroredWriterPid);
	MirroredWriterStartToken = QueryWriterStartToken(MirroredWriterPid);
	LastFrameIndex = 0;
	LastFrameAdvanceSeconds = FPlatformTime::Seconds();
	return true;
}

bool UAcBridgeSubsystem::TryReadFrame(AcBridgeFrame* Frame, bool bTickProfile, double& ReadMsAccum)
{
	if (Reader->IsNative())
	{
		AcDomainProfile::FScopedMs Scope(bTickProfile, ReadMsAccum);
		// The view toggle is already in this frame's input buffer. Capture its native sidecar
		// with the world frame so scene entry does not have to request a second copy next tick.
		const UAcLegacyViewDomain* LegacyView = GetDomain<UAcLegacyViewDomain>();
		const bool bWasConnected = Reader->IsConnected();
		{ TRACE_CPUPROFILER_EVENT_SCOPE(AcTick_NativeFrame); Reader->RefreshNativeFrame(LegacyView && LegacyView->NeedsNativeEntryFrame()); }
		if (bWasConnected && !Reader->IsConnected() && Lobby && Lobby->GetPhase() == EAcLobbyPhase::NativeInWorld)
		{
			// The native worker can leave InWorld between Lobby's prefix tick and RefreshNativeFrame.
			// Catch Lobby up before HandleOutOfWorldFrame and OnBridgeLost inspect the session phase (#7391).
			Lobby->SyncNativeSession();
		}
		return Reader->ReadFrame(*Frame, reinterpret_cast<AcAnimationPartFrame*>(AnimationPartBuffer.GetData()),
			reinterpret_cast<AcTranslucencyFrame*>(TranslucencyBuffer.GetData()),
			reinterpret_cast<AcAttachmentFrame*>(AttachmentBuffer.GetData()), &FrameBufferPalettes);
	}
	if (!Reader->IsConnected() && !TryConnectReader(Frame, bTickProfile, ReadMsAccum))
	{
		return false;
	}
	bool bFrameRead = false;
	{
		AcDomainProfile::FScopedMs Scope(bTickProfile, ReadMsAccum);
		bFrameRead = Reader->ReadFrame(*Frame, reinterpret_cast<AcAnimationPartFrame*>(AnimationPartBuffer.GetData()),
			reinterpret_cast<AcTranslucencyFrame*>(TranslucencyBuffer.GetData()),
			reinterpret_cast<AcAttachmentFrame*>(AttachmentBuffer.GetData()), &FrameBufferPalettes);
	}
	if (!bFrameRead)
	{
		// Read couldn't settle, contract mismatch, or the writer vanished. If the
		// section is gone, drop our mirror and reconnect later.
		if (!Reader->IsConnected())
		{
			bLastFrameInWorld = false;
			if (bWorldPresentationHibernated)
			{
				SetWorldPresentationHibernated(false);
			}
			if (Input) Input->SynchronizeBridgeEpoch(0u);
			if (SurfaceResponse) SurfaceResponse->OnBridgeDisconnected();
			DestroyAllMirrored();
		}
		else if (SurfaceResponse)
		{
			// The mapping is still live, so preserve the rendered world and durable surface
			// history. Only close the ADR 0029 publication/service window until a coherent
			// frame dispatch republishes it; otherwise out-of-dispatch P3 children can consume
			// a stale snapshot while the seqlock writer is unsettled.
			SurfaceResponse->OnBridgeFrameUnsettled();
		}
		return false;
	}
	return true;
}

void UAcBridgeSubsystem::HandleOutOfWorldFrame(AcBridgeFrame* Frame, UWorld* World, float DeltaTime,
	bool bTickProfile, double& DispatchMsAccum)
{
	if (bWorldPresentationHibernated)
	{
		SetWorldPresentationHibernated(false);
	}
	{
		AcDomainProfile::FScopedMs Scope(bTickProfile, DispatchMsAccum);
		DispatchDomains(Frame, World, DeltaTime, /*bInWorld=*/false);
	}
	// Leaving the world is a transition, not a per-frame state: reap once, on the first
	// out-of-world frame. Repeating every domain's OnBridgeLost on each char-select frame cost
	// the game thread ~43 ms a frame (the biome domain re-derives its certified motion set from
	// the whole artifact on every call) and churned the cursor and audio state (#2159).
	if (!bOutOfWorldTornDown)
	{
		DestroyAllMirrored();
		bOutOfWorldTornDown = true;
	}
	if (Input)
	{
		// Drain any out-of-world clicks so they can't fire on login.
		Input->ConsumeUsePressed();
		Input->ConsumeSelectPressed();
		Input->ConsumeExaminePressed();
	}
}

void UAcBridgeSubsystem::PublishLatchedObjectCommands(const AcBridgeFrame* Frame)
{
	// Object commands (protocol v18/v19): the input layer latched intents -- select
	// (single click), use (F / LMB double-click), examine (RMB click without drag).
	// Pick the mirrored live object under the cursor ONCE and publish the one-shot
	// command(s); the bridge calls the client's own paths and the server does the rest
	// (move-to, door motion, appraisal response, "can't reach" errors). Runs after the
	// domain dispatch so the pick tests THIS tick's mirrored actors. Order matters when
	// a select and a use latch in the same tick (a fast double-click): select is sent
	// FIRST so the two seq bumps coalesce bridge-side to the use (which selects anyway).
	if (Input)
	{
		const bool bSelect = Input->ConsumeSelectPressed();
		const bool bUse = Input->ConsumeUsePressed();
		const bool bExamine = Input->ConsumeExaminePressed();
		if (bSelect || bUse || bExamine)
		{
			UAcPickDebugDomain* PickDebug = UAcPickDebugDomain::IsEnabled() ? GetDomain<UAcPickDebugDomain>() : nullptr;
			FAcWorldPickReport PickReport;
			const uint32 TargetId = PickUseTargetUnderCursor(Frame->header.player_object_id,
				PickDebug ? &PickReport : nullptr);
			if (PickDebug)
			{
				TArray<FString> Verbs;
				if (bSelect) { Verbs.Add(TEXT("select")); }
				if (bUse) { Verbs.Add(TEXT("use")); }
				if (bExamine) { Verbs.Add(TEXT("examine")); }
				PickDebug->NoteCommandPick(PickReport, FString::Join(Verbs, TEXT("+")));
			}
			if (TargetId == 0 && (bSelect || bUse))
			{
				LogEmptyClickPick(Frame->header.player_object_id, PickDebug ? &PickReport : nullptr);
			}
			const UAcLegacyViewDomain* View = GetDomain<UAcLegacyViewDomain>();
			if (bSelect && (TargetId || !View || !View->UsesEmulatedWorldPicking()))
			{
				// Retail's found-object callback leaves the selection alone on a miss.
				Input->SendObjectCommand(AC_USE_VERB_SELECT, TargetId);
			}
			// The pick can return the player (a last-resort candidate): retail lets you
			// select and assess yourself, but never "use" yourself.
			if (bUse && TargetId != 0 && TargetId != Frame->header.player_object_id)
			{
				Input->SendObjectCommand(AC_USE_VERB_USE, TargetId);
			}
			if (bExamine && TargetId != 0)
			{
				Input->SendObjectCommand(AC_USE_VERB_EXAMINE, TargetId);
			}
		}
	}
}

void UAcBridgeSubsystem::RebaseForFrame(const AcBridgeFrame& Frame)
{
	const AcCamera& Camera = Frame.header.camera;
	uint32 CellId = Camera.mode ? Camera.cell_id : 0;
	AcVec3 Origin = Camera.origin;
	if (Reader && Reader->IsNative() && Frame.header.object_count)
	{
		const AcObject& Player = Frame.objects[0]; // The native publisher places the player first.
		CellId = Player.cell_id;
		Origin = Player.origin;
	}
	if (CellId)
	{
		MaybeRebaseWorldOrigin(FVector(
			static_cast<float>((CellId >> 24) & 0xFF) * AcLandblockMeters + Origin.x,
			static_cast<float>((CellId >> 16) & 0xFF) * AcLandblockMeters + Origin.y,
			0.0f), Frame);
	}
}

void UAcBridgeSubsystem::MaybeRebaseWorldOrigin(const FVector& AnchorAcWorldMeters, const AcBridgeFrame& Frame)
{
	UWorld* World = GetWorld();
	if (!World || !World->Scene)
	{
		// The engine moves the render scene with it, and the world of a layout test has none.
		return;
	}
	// Anchor absolute UE cm (X/Y only). If the view has drifted past the threshold from the current
	// origin, re-center on it. SetNewWorldOrigin shifts every actor so absolute positions are
	// preserved while the numeric coords near the camera shrink -- restoring shadow-map precision.
	const double Ax = static_cast<double>(AnchorAcWorldMeters.X) * AcUtil::AcToUe;
	const double Ay = -static_cast<double>(AnchorAcWorldMeters.Y) * AcUtil::AcToUe;
	const FIntVector& O = World->OriginLocation;
	const double RelX = Ax - static_cast<double>(O.X);
	const double RelY = Ay - static_cast<double>(O.Y);
	const double ThreshCm = FMath::Max(50000.0,
		static_cast<double>(CVarShadowRebaseThresholdM.GetValueOnGameThread()) * AcUtil::AcToUe);
	if (FMath::Abs(RelX) < ThreshCm && FMath::Abs(RelY) < ThreshCm)
	{
		return; // still near the origin -- no rebase needed
	}
	const FIntVector NewOrigin(FMath::RoundToInt(Ax), FMath::RoundToInt(Ay), 0);
	// A teleport can leave thousands of outgoing scenery query bodies behind.
	// Retire those before Chaos individually moves them to the new origin.
	if (Streamer && !Streamer->PrepareForWorldOriginShift(Frame))
	{
		return;
	}
	if (World->SetNewWorldOrigin(NewOrigin))
	{
		// UE offsets existing light proxies without queuing their GPU Scene updates.
		// A deferred rebase can already have destination lights; publish their new
		// transforms before the portal capture consumes the scene in this tick.
		if (World->Scene)
		{
			for (TObjectIterator<ULightComponent> It; It; ++It)
			{
				if (It->GetWorld() == World && It->IsRegistered())
				{
					World->Scene->UpdateLightTransform(*It);
				}
			}
		}
		// Keep MPC_AcWorld.WorldOriginCm in lockstep: M_AcTerrainSplat adds it back to the shader's
		// origin-relative world position so its world-anchored control/tile UVs stay put across
		// rebases (otherwise splats misalign and roads vanish -- the PR #201 regression).
		if (const UAcAssetLibrary* Assets = GetDomain<UAcAssetLibrary>(); Assets && Assets->WorldOriginMPC)
		{
			if (UMaterialParameterCollectionInstance* Inst =
				World->GetParameterCollectionInstance(Assets->WorldOriginMPC))
			{
				Inst->SetVectorParameterValue(TEXT("WorldOriginCm"), FLinearColor(
					static_cast<float>(NewOrigin.X), static_cast<float>(NewOrigin.Y),
					static_cast<float>(NewOrigin.Z), 0.0f));
			}
		}
		UE_LOG(LogAcBridge, Log, TEXT("AC shadow rebase: world origin -> (%d, %d) cm (view drifted %.0f m)"),
			NewOrigin.X, NewOrigin.Y, FMath::Sqrt(RelX * RelX + RelY * RelY) / AcUtil::AcToUe);
	}
}

// (The object-mirror code that lived here -- the per-object spawn/move/despawn loop, texture
// overrides, part-swap composition + palette tinting, setup lights + particle emitters, and the
// animation state machine -- moved to the AcObjectMirror*.cpp files with the object-mirror extraction,
// ADR 0010 P6. The world-streaming code moved to the AcWorldStreamer*.cpp files in P5.)
