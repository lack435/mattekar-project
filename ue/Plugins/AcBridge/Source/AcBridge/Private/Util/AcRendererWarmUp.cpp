#include "Util/AcRendererPipelines.h"
#include "Util/AcRendererWarmUpLight.h"

#include "AcBridgeLog.h"
#include "AcExaminePreviewDomain.h"
#include "AcSceneExposure.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/RendererSettings.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/App.h"
#include "PreviewScene.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "RenderingThread.h"
#include "UnrealClient.h"
#include "UnrealEngine.h"
#include "UObject/StrongObjectPtr.h"

static TAutoConsoleVariable<bool> CVarRendererWarmUp(
	TEXT("ac.RendererWarmUp"), true,
	TEXT("At start-up, draw once off screen what the renderer otherwise first compiles pipelines for in play (#9564).\n")
	TEXT("Read once, before the first map: set it on the command line (-ini:Engine:[SystemSettings]:ac.RendererWarmUp=0)."),
	ECVF_ReadOnly);

static constexpr float WarmUpLightRadius = 200.0f;
static constexpr double WarmUpLightDistance = 300.0;
static constexpr int32 WarmUpTargetEdge = 256;

namespace
{
class FAcWarmUpLightProxy final : public FPrimitiveSceneProxy
{
public:
	explicit FAcWarmUpLightProxy(const UPrimitiveComponent& Component) : FPrimitiveSceneProxy(&Component) {}

	SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}
	uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }

	FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Relevance;
		Relevance.bDrawRelevance = IsShown(View);
		Relevance.bDynamicRelevance = true;
		Relevance.bHasSimpleLights = true;
		return Relevance;
	}

	void GatherSimpleLights(const FSceneViewFamily&, FSimpleLightArray& OutParticleLights) const override
	{
		FSimpleLightEntry Light;
		Light.Color = FVector3f::ZeroVector;
		Light.Radius = WarmUpLightRadius;
		Light.Exponent = 0.0f;
		Light.VolumetricScatteringIntensity = 0.0f;
		Light.bAffectTranslucency = true;
		OutParticleLights.InstanceData.Add(Light);
		FSimpleLightPerViewEntry Place;
		Place.Position = GetBounds().Origin;
		OutParticleLights.PerViewData.Add(Place);
	}
};
}

FPrimitiveSceneProxy* UAcRendererWarmUpLight::CreateSceneProxy()
{
	return new FAcWarmUpLightProxy(*this);
}

FBoxSphereBounds UAcRendererWarmUpLight::CalcBounds(const FTransform& LocalToWorld) const
{
	return FBoxSphereBounds(FSphere(LocalToWorld.GetLocation(), WarmUpLightRadius));
}

/** The world view's grade as night falls (UAcLightingController::UpdateSceneExposure), for the capture alone: the night's
 *  local exposure and bloom each draw with their own pipelines. */
static void ApplyNight(FPostProcessSettings& Settings, float BloomThreshold)
{
	AcSceneExposure::ApplyWorld(Settings, /*bAutomatic*/ true, EAcExposureZone::Surface, 0.0f, 0.0f, 0.0f);
	AcSceneExposure::ApplyNightShadowGrade(Settings, EAcExposureZone::Surface, 1.0f, 1.0f, 1.0f, 0.09f, 0.8f);
	Settings.bOverride_TonemappingMethod = true;
	Settings.TonemappingMethod = ETonemappingMethod::Filmic;
	Settings.bOverride_BloomIntensity = true;
	Settings.BloomIntensity = 1.0f;
	Settings.bOverride_BloomThreshold = true;
	Settings.BloomThreshold = BloomThreshold;
}

/** What the game's picture is drawn into (FSceneViewport, FSlateRHIRenderer): the tonemapper has a pipeline for each format. */
static EPixelFormat GetScreenFormat()
{
	const TConsoleVariableData<int32>* const Format = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.DefaultBackBufferPixelFormat"));
	return Format ? EDefaultBackBufferPixelFormat::Convert2PixelFormat(EDefaultBackBufferPixelFormat::FromInt(Format->GetValueOnGameThread()))
		: PF_A2B10G10R10;
}

static void DrawAll()
{
	const double Started = FPlatformTime::Seconds();
	{
		// A scene and captures of its own: nothing here is in the game's world, and no view, volume or setting of the
		// game's is touched.
		// Not an editor's scene, which is the default: outside the editor the engine draws no component of one (#10109).
		FPreviewScene Scene(FPreviewScene::ConstructionValues().SetEditor(false).SetCreateDefaultLighting(false)
			.SetCreatePhysicsScene(false).SetTransactional(false).AllowAudioPlayback(false));
		TArray<TStrongObjectPtr<UObject>> Held;
		const auto Capture = [&Scene, &Held](EPixelFormat Format, int32 Width, TFunctionRef<void(USceneCaptureComponent2D&)> Configure)
		{
			UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
			Held.Emplace(Target);
			Target->InitCustomFormat(Width, WarmUpTargetEdge, Format, /*bInForceLinearGamma*/ false);
			Target->UpdateResourceImmediate(true);
			USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>();
			Held.Emplace(Camera);
			Camera->bCaptureEveryFrame = false;
			Camera->bCaptureOnMovement = false;
			Camera->TextureTarget = Target;
			Configure(*Camera);
			Scene.AddComponent(Camera, FTransform::Identity);
			Camera->CaptureScene();
		};
		UAcRendererWarmUpLight* Light = NewObject<UAcRendererWarmUpLight>();
		Held.Emplace(Light);
		Scene.AddComponent(Light, FTransform(FVector(WarmUpLightDistance, 0.0, 0.0)));

		// The first item examined, or the character in the inventory; and the first spell with a particle light.
		Capture(PF_FloatRGBA, WarmUpTargetEdge, [Light](USceneCaptureComponent2D& Camera)
		{
			AcExaminePreview::ConfigureCapture(Camera);
			Camera.ShowOnlyComponent(Light);
		});
		// The blurs have a pipeline for each number of samples, which goes by the width of the picture.
		const EPixelFormat ScreenFormat = GetScreenFormat();
		const int32 ScreenWidth = FMath::Clamp(GSystemResolution.ResX, WarmUpTargetEdge, 8192);
		// Nightfall: bloom has no threshold early in it, then one (AcSceneExposure::NightBloom).
		for (const float BloomThreshold : {-1.0f, 1.0f})
		{
			Capture(ScreenFormat, ScreenWidth, [BloomThreshold](USceneCaptureComponent2D& Camera)
			{
				Camera.CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
				ApplyNight(Camera.PostProcessSettings, BloomThreshold);
				// Lumen would light a scene of nothing, with pipelines the engine asks for itself.
				Camera.PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
				Camera.PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
				Camera.PostProcessSettings.bOverride_ReflectionMethod = true;
				Camera.PostProcessSettings.ReflectionMethod = EReflectionMethod::None;
			});
		}
		// The first rain or snow: which roofs shelter the ground (UAcWeatherDomain::UpdateRoofHeightMask).
		Capture(PF_R32_FLOAT, WarmUpTargetEdge, [](USceneCaptureComponent2D& Camera)
		{
			Camera.CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
		});
		// The first snow: clearing its new depth targets, which draws with a pipeline for their format
		// (UAcSurfaceResponseDomain::EnsureSnowResources).
		UTextureRenderTarget2D* SnowDepth = NewObject<UTextureRenderTarget2D>();
		Held.Emplace(SnowDepth);
		SnowDepth->InitCustomFormat(WarmUpTargetEdge, WarmUpTargetEdge, PF_G16R16F, /*bInForceLinearGamma*/ false);
		SnowDepth->UpdateResourceImmediate(true);
		UKismetRenderingLibrary::ClearRenderTarget2D(Scene.GetWorld(), SnowDepth, FLinearColor::Black);
	}
	const double Asked = FPlatformTime::Seconds();
	ENQUEUE_RENDER_COMMAND(AcRendererWarmedUp)([Started, Asked, Width = GSystemResolution.ResX, Format = GetScreenFormat()](FRHICommandListImmediate& RHICmdList)
	{
		RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
		UE_LOG(LogAcBridge, Display, TEXT("AC_RENDERER_WARMUP width=%d format=%s game_ms=%.0f drawn_ms=%.0f"), Width, GetPixelFormatString(Format),
			(Asked - Started) * 1000.0, (FPlatformTime::Seconds() - Started) * 1000.0);
	});
}

void AcRendererPipelines::DrawOffscreenOnce()
{
	check(IsInGameThread());
	static bool bDone = false;
	if (bDone || !CVarRendererWarmUp.GetValueOnGameThread() || !FApp::CanEverRender() || IsRunningCommandlet())
	{
		return;
	}
	bDone = true;
	DrawAll();
}
