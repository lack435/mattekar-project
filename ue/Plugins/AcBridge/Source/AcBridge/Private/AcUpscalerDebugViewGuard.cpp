#include "AcUpscalerDebugViewGuard.h"

#include "AcBridgeLog.h"
#include "Features/IModularFeatures.h"
#include "IUpscalerModularFeature.h"
#include "SceneViewExtensionContext.h"
#include "ShowFlags.h"
#include "UnrealClient.h"
#include "ViewportClient.h"

using FUpscalerFeature = UE::VirtualProduction::IUpscalerModularFeature;

static TOptional<FSceneViewExtensionIsActiveFunctor> DebugViewFunctor;
static TArray<FUpscalerFeature*> GuardedUpscalers;
static FDelegateHandle RegisteredHandle;
static FDelegateHandle UnregisteredHandle;
static bool bStandingAside = false;

// Game thread: the engine gathers a frame's view extensions before it renders the frame.
static TOptional<bool> StandAsideForDebugView(const ISceneViewExtension*, const FSceneViewExtensionContext& Context)
{
	FViewportClient* Client = Context.Viewport ? Context.Viewport->GetClient() : nullptr;
	const FEngineShowFlags* ClientShowFlags = Client ? Client->GetEngineShowFlags() : nullptr;
	if (!ClientShowFlags)
	{
		return TOptional<bool>();
	}
	// Extensions are gathered before the viewport applies the ShowFlag.* console overrides to
	// the frame's flags (UGameViewportClient::Draw), so apply them to a copy here.
	FEngineShowFlags ShowFlags = *ClientShowFlags;
	EngineShowFlagOverride(ESFIM_Game, VMI_Lit, ShowFlags, false);
	const bool bStandAside = AcUpscalerDebugViewGuard::RequiresSpatialUpscale(ShowFlags);
	if (bStandAside != bStandingAside)
	{
		bStandingAside = bStandAside;
		UE_LOG(LogAcBridge, Log, TEXT("Upscaler: %s"), bStandAside
			? TEXT("standing aside while a buffer or subsurface visualization renders with spatial upscaling")
			: TEXT("visualization off; the upscaler decides again"));
	}
	return bStandAside ? TOptional<bool>(false) : TOptional<bool>();
}

static void Guard(FUpscalerFeature& Upscaler)
{
	if (!GuardedUpscalers.Contains(&Upscaler) && Upscaler.AddSceneViewExtensionIsActiveFunctor(*DebugViewFunctor))
	{
		GuardedUpscalers.Add(&Upscaler);
	}
}

static void OnFeatureRegistered(const FName& Type, IModularFeature* Feature)
{
	if (Feature && Type == FUpscalerFeature::ModularFeatureName)
	{
		Guard(*static_cast<FUpscalerFeature*>(Feature));
	}
}

static void OnFeatureUnregistered(const FName& Type, IModularFeature* Feature)
{
	// The upscaler's functors go with it; only forget it.
	if (Type == FUpscalerFeature::ModularFeatureName)
	{
		GuardedUpscalers.Remove(static_cast<FUpscalerFeature*>(Feature));
	}
}

namespace AcUpscalerDebugViewGuard
{
	bool RequiresSpatialUpscale(const FEngineShowFlags& ShowFlags)
	{
		return ShowFlags.VisualizeBuffer || ShowFlags.VisualizeSSS;
	}

	void Startup()
	{
		if (DebugViewFunctor.IsSet())
		{
			return;
		}
		DebugViewFunctor.Emplace();
		DebugViewFunctor->IsActiveFunction = &StandAsideForDebugView;
		IModularFeatures& Features = IModularFeatures::Get();
		RegisteredHandle = Features.OnModularFeatureRegistered().AddStatic(&OnFeatureRegistered);
		UnregisteredHandle = Features.OnModularFeatureUnregistered().AddStatic(&OnFeatureUnregistered);
		IModularFeatures::FScopedLockModularFeatureList ScopedLock;
		for (FUpscalerFeature* Upscaler : Features.GetModularFeatureImplementations<FUpscalerFeature>(FUpscalerFeature::ModularFeatureName))
		{
			if (Upscaler)
			{
				Guard(*Upscaler);
			}
		}
	}

	void Shutdown()
	{
		if (!DebugViewFunctor.IsSet())
		{
			return;
		}
		IModularFeatures& Features = IModularFeatures::Get();
		Features.OnModularFeatureRegistered().Remove(RegisteredHandle);
		Features.OnModularFeatureUnregistered().Remove(UnregisteredHandle);
		for (FUpscalerFeature* Upscaler : GuardedUpscalers)
		{
			Upscaler->RemoveSceneViewExtensionIsActiveFunctor(DebugViewFunctor->GetGuid());
		}
		GuardedUpscalers.Reset();
		DebugViewFunctor.Reset();
		bStandingAside = false;
	}
}
