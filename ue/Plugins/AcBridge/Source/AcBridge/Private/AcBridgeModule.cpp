#include "Modules/ModuleManager.h"
#include "AcBridgeLog.h"
#include "AcAssetManifestLoaders.h"
#include "AcSurfaceWeatherManifestLoader.h"
#include "AcDomainSources.h"
#include "AcAutomationScalabilityHold.h"
#include "AcAutomationWorldReclaim.h"
#include "AcFirstUseWaits.h"
#include "AcGameThreadStallWatch.h"
#include "AcHiddenFramePacing.h"
#include "AcLobbyNativeServerData.h"
#include "AcInstancedLod.h"
#include "AcCrowdMenu.h"
#include "AcInputActionCatalog.h"
#include "AcLobbyDomain.h"
#include "AcDryGround.h"
#include "AcMusicSampleBank.h"
#include "AcOriginalViewIndoor.h"
#if AC_WITH_MCP_SERVER
#include "AcMcpServer.h"
#endif
#include "Interfaces/IPluginManager.h"
#include "MattekarMeshRepresentation.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"
#include "AcRuntimeAnimCodecProof.h"
#include "AcRuntimeContentCacheMeshRep.h"
#include "AcRuntimeContentPackageProof.h"
#include "AcRuntimeContentStressProof.h"
#include "AcScreenshot.h"
#include "AcSeasonDomain.h"
#include "AcShadowCasterRefresh.h"
#include "AcWornGarments.h"
#include "AcDistanceFieldRebuild.h"
#include "AcUiModActions.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUpscalerDebugViewGuard.h"
#include "AcPixelStreamingOrigins.h"
#include "AcUiThemeOverlays.h"
#include "AcWindowsApplication.h"
#include "Util/AcRendererPipelines.h"
#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#if !UE_BUILD_SHIPPING
#include "AcOriginalViewProbe.h"
#include "AcPanelCapture.h"
#endif

DEFINE_LOG_CATEGORY(LogAcBridge);
DEFINE_LOG_CATEGORY(LogAcWorldStream);
DEFINE_LOG_CATEGORY(LogAcAssets);
DEFINE_LOG_CATEGORY(LogAcRuntimeContent);
DEFINE_LOG_CATEGORY(LogAcAudio);
DEFINE_LOG_CATEGORY(LogAcInventory);
DEFINE_LOG_CATEGORY(LogAcWeather);
DEFINE_LOG_CATEGORY(LogAcCharacter);
DEFINE_LOG_CATEGORY(LogAcObjectMirror);
DEFINE_LOG_CATEGORY(LogAcLighting);
DEFINE_LOG_CATEGORY(LogAcCursor);
DEFINE_LOG_CATEGORY(LogAcTeleport);
DEFINE_LOG_CATEGORY(LogAcCamera);
DEFINE_LOG_CATEGORY(LogAcUi);

// The world subsystem (UAcBridgeSubsystem) drives the mirror once a world exists; the module-level
// work is the opt-in -game MCP server (AcMcpServer.h), which has no world to hang off, and the UI
// theme's load point (its overlays load once the engine is up, never while painting).
class FAcBridgeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (!AllShaderSourceDirectoryMappings().Contains(TEXT("/Plugin/AcBridge")))
		{
			AddShaderSourceDirectoryMapping(TEXT("/Plugin/AcBridge"),
				FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("AcBridge"))->GetBaseDir(), TEXT("Shaders")));
		}
		// Before any binding is read: a saved binding on one of these keys must find it.
		AcInputKeys::Register();
		AcUiModActions::RegisterInstalled();
		AcDomainSources::ApplyLaunchOptions();
		AcWindowsApplication::CaptureAtStartup();
		AcPixelStreamingOrigins::AllowHostAddresses();
		AcRuntimeContentPackageProof::StartupIfRequested();
		AcRuntimeContentStressProof::StartupIfRequested();
		AcRuntimeAnimCodecProof::RunIfRequested();
		AcUpscalerDebugViewGuard::Startup();
		AcSeason::ApplyAvailabilityStartupDefault();
		AcLobbyServerData::ApplyStartupDefault();
		AcInstancedLod::ApplyLodFadeStartupDefault();
		AcWornGarments::ApplyPreviewStartupDefault();
		FAcDryGround::ApplyStartupDefaults();
		AcShadowCasterRefresh::Startup();
		AcAutomationWorldReclaim::Startup();
		AcAutomationScalabilityHold::Startup();
		AcGameThreadStallWatchdog::Startup();
		AcHiddenFramePacing::StartupIfHidden();
		AcFirstUseWaits::StartupIfRequested();
		AcUiPresentation::InstallTestThemeHold();
#if AC_WITH_MCP_SERVER
		AcMcpServer::StartupIfRequested();
#endif
		PreExitHandle = FCoreDelegates::OnEnginePreExit.AddLambda([]()
		{
			AcAssetLibraryPrivate::WaitForParticleManifestLoads();
			AcAssetLibraryPrivate::WaitForSurfaceIdentityRegistryLoads();
			WaitForAcMusicSampleBankReleases();
			AcOriginalView::WaitForIndoorDatReleases();
		});
		if (GEngine != nullptr && GEngine->IsInitialized())
		{
			LoadWithEngine();
		}
		else
		{
			EngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(&LoadWithEngine);
		}
	}

	virtual void ShutdownModule() override
	{
		AcDomainSources::Unregister();
		if (EngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(EngineInitHandle);
			EngineInitHandle.Reset();
		}
		AcCrowdMenu::Shutdown();
		AcUiThemeOverlays::Shutdown();
		AcUpscalerDebugViewGuard::Shutdown();
		AcShadowCasterRefresh::Shutdown();
		AcDistanceFieldRebuild::Shutdown();
		AcAutomationWorldReclaim::Shutdown();
		AcAutomationScalabilityHold::Shutdown();
		AcGameThreadStallWatchdog::Shutdown();
		AcHiddenFramePacing::Shutdown();
		AcFirstUseWaits::Shutdown();
		AcUiPresentation::UninstallTestThemeHold();
#if !UE_BUILD_SHIPPING
		AcOriginalViewProbe::Shutdown();
#endif
		AcRuntimeContentPackageProof::Shutdown();
		AcRuntimeContentStressProof::Shutdown();
		AcScreenshot::Shutdown();
		AcWindowsApplication::Shutdown();
		// Representation builds a cancelled cache or the streamer detached still run this module's
		// code (#5679); stopped first, a running one returns at its next brick or direction (#7307).
		MattekarMeshRepresentation::StopRepresentationBuildsForExit();
		AcRuntimeContentCachePrivate::WaitForDetachedMeshRepresentationBuilds();
#if !UE_BUILD_SHIPPING
		AcPanelCapture::Shutdown();
#endif
#if AC_WITH_MCP_SERVER
		AcMcpServer::Shutdown();
#endif
		if (PreExitHandle.IsValid())
		{
			FCoreDelegates::OnEnginePreExit.Remove(PreExitHandle);
			PreExitHandle.Reset();
		}
		AcAssetLibraryPrivate::WaitForParticleManifestLoads();
		AcAssetLibraryPrivate::WaitForSurfaceIdentityRegistryLoads();
		WaitForAcMusicSampleBankReleases();
		AcOriginalView::WaitForIndoorDatReleases();
		UAcLobbyDomain::DrainRetiringNativeSessions();
	}

private:
	/** What needs the engine up. */
	static void LoadWithEngine()
	{
		AcUiTheme::LoadAtStartup();
		AcRendererPipelines::RequestAtStartup();
		AcRendererPipelines::DrawOffscreenOnce();
	}

	FDelegateHandle EngineInitHandle;
	FDelegateHandle PreExitHandle;
};

IMPLEMENT_MODULE(FAcBridgeModule, AcBridge);
