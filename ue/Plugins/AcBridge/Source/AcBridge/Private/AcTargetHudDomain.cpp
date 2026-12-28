#include "AcTargetHudDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcTargetHud.h"
#include "AcBridgeLog.h"
#include "AcFrameContext.h" // FAcFrameContextV2 -- Ctx.bInWorld; own the include (unity-blob independence)
#include "Blueprint/UserWidget.h"
#include "Engine/GameViewportClient.h"

static TAutoConsoleVariable<int32> CVarTargetHud(
	TEXT("ac.TargetHud"), 1,
	TEXT("Show the target/selection HUD (name, health, and appraisal details). 0 disables it."),
	ECVF_Default);

void UAcTargetHudDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ResolvedHudClass = nullptr;
	bHudClassResolved = false;
}

void UAcTargetHudDomain::Deinitialize()
{
	TeardownHud();
	ResolvedHudClass = nullptr;
	bHudClassResolved = false;
	Subsystem = nullptr;
}

void UAcTargetHudDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// Taken every frame, so that a press with nothing to show it on is over and not kept for a later session.
	UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const bool bInspects = Input && Input->ConsumeGamepadInspect();
	if (CVarTargetHud.GetValueOnGameThread() == 0)
	{
		TeardownHud();
		return;
	}
	// Every out-of-world DispatchDomains call is immediately followed by OnBridgeLost. Do not create
	// a widget just to tear it down later in the same frame at character select or during a stall.
	if (!Ctx.bInWorld)
	{
		return;
	}
	EnsureHud();
	if (HudWidget != nullptr && Subsystem != nullptr)
	{
		// The frame's accent follows the selection's radar pip each frame (it repaints only on a change).
		if (const UAcUiModel* UiModel = Subsystem->GetUiModel())
		{
			HudWidget->SetAccent(AcTargetHud::ResolveAccent(*UiModel, UiModel->GetSelection().SelectedIid));
		}
		if (bInspects && HudWidget->GetDisplayedIid() != 0)
		{
			HudWidget->ToggleDetails();
		}
		HudWidget->SyncDrawOrder();
	}
}

void UAcTargetHudDomain::OnBridgeLost()
{
	TeardownHud();
}

FString UAcTargetHudDomain::GetResolvedHudClassPath() const
{
	return ResolvedHudClass ? ResolvedHudClass->GetPathName() : FString();
}

void UAcTargetHudDomain::EnsureHud()
{
	if (HudWidget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return; // no viewport yet (early load) -- try again next tick
	}
	HudWidget = CreateWidget<UAcTargetHudWidget>(World, ResolveHudClass());
	if (HudWidget != nullptr)
	{
		UAcUiWindowManager::PresentIn(Subsystem, HudWidget);
	}
}

TSubclassOf<UAcTargetHudWidget> UAcTargetHudDomain::ResolveHudClass()
{
	if (bHudClassResolved)
	{
		return ResolvedHudClass;
	}
	bHudClassResolved = true;
	ResolvedHudClass = UAcTargetHudWidget::StaticClass();
	if (!HudWidgetClass.IsNull())
	{
		if (UClass* LoadedClass = HudWidgetClass.LoadSynchronous();
			LoadedClass != nullptr && LoadedClass->IsChildOf(UAcTargetHudWidget::StaticClass()))
		{
			ResolvedHudClass = LoadedClass;
		}
		else
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Target HUD skin %s did not load as a UAcTargetHudWidget; using the native HUD."),
				*HudWidgetClass.ToString());
		}
	}
	return ResolvedHudClass;
}

void UAcTargetHudDomain::TeardownHud()
{
	if (HudWidget != nullptr)
	{
		HudWidget->RemoveFromParent();
		HudWidget = nullptr;
	}
}
