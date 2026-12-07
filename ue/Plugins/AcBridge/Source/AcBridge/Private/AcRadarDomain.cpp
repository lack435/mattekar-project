#include "AcRadarDomain.h"

#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcRadar.h"
#include "AcRetailUiDomain.h"
#include "AcFrameContext.h" // FAcFrameContextV2 -- Ctx.bInWorld; own the include (unity-blob independence)
#include "AcUiModel.h"
#include "Blueprint/UserWidget.h"
#include "Engine/GameViewportClient.h"

static TAutoConsoleVariable<int32> CVarRadar(
	TEXT("ac.Radar"), 1,
	TEXT("Show the native semantic radar. 0 disables it."),
	ECVF_Default);

void UAcRadarDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ResolvedRadarClass = nullptr;
	bRadarClassResolved = false;
}

void UAcRadarDomain::Deinitialize()
{
	TeardownRadar();
	ResolvedRadarClass = nullptr;
	bRadarClassResolved = false;
	Subsystem = nullptr;
}

void UAcRadarDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (CVarRadar.GetValueOnGameThread() == 0)
	{
		TeardownRadar();
		return;
	}
	if (!Ctx.bInWorld)
	{
		return;
	}
	EnsureRadar();
	if (RadarWidget != nullptr)
	{
		const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
		const bool bValid = Model != nullptr && Model->GetRadar().bValid;
		RadarWidget->SetRadarVisible(bValid);
		// Original View draws retail's radar with the player's DAT art (#5142) on its retail UI host (#5387).
		const UAcLegacyViewDomain* LegacyView = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
		const bool bRetail = LegacyView && LegacyView->IsRetailUiHosted();
		RadarWidget->SetRetailUiHost(bRetail ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr);
		RadarWidget->SetOriginalViewAppearance(bRetail ? LegacyView->GetNativeUiPreviewAppearance() : nullptr);
		RadarWidget->TickHostedRetailRadar(bValid);
	}
}

void UAcRadarDomain::OnBridgeLost()
{
	TeardownRadar();
}

bool UAcRadarDomain::IsRadarVisible() const
{
	return RadarWidget != nullptr && RadarWidget->GetVisibility() != ESlateVisibility::Collapsed;
}

bool UAcRadarDomain::IsRetailRadarShown() const
{
	return IsRadarVisible() && RadarWidget->IsRetailWindowShown();
}

FString UAcRadarDomain::GetResolvedRadarClassPath() const
{
	return ResolvedRadarClass ? ResolvedRadarClass->GetPathName() : FString();
}

void UAcRadarDomain::EnsureRadar()
{
	if (RadarWidget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	RadarWidget = CreateWidget<UAcRadarWidget>(World, ResolveRadarClass());
	if (RadarWidget != nullptr)
	{
		UAcUiWindowManager::PresentIn(Subsystem, RadarWidget);
	}
}

TSubclassOf<UAcRadarWidget> UAcRadarDomain::ResolveRadarClass()
{
	if (bRadarClassResolved)
	{
		return ResolvedRadarClass;
	}
	bRadarClassResolved = true;
	ResolvedRadarClass = UAcRadarWidget::StaticClass();
	if (!RadarWidgetClass.IsNull())
	{
		if (UClass* LoadedClass = RadarWidgetClass.LoadSynchronous();
			LoadedClass != nullptr && LoadedClass->IsChildOf(UAcRadarWidget::StaticClass()))
		{
			ResolvedRadarClass = LoadedClass;
		}
	}
	return ResolvedRadarClass;
}

void UAcRadarDomain::TeardownRadar()
{
	if (RadarWidget != nullptr)
	{
		RadarWidget->RemoveFromParent();
		RadarWidget = nullptr;
	}
}
