#include "AcBridgeSubsystem.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcObjectMirror.h"
#include "AcOverlayComposite.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcTeleportGate.h"
#include "AcVideoMemory.h"
#include "AcWorldHibernateRenderer.h"
#include "AcWorldStreamer.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

static const TCHAR* DescribeHibernatePhase(EAcWorldHibernateRendererPhase Phase)
{
	switch (Phase)
	{
	case EAcWorldHibernateRendererPhase::Active:
		return TEXT("active");
	case EAcWorldHibernateRendererPhase::FlushingRenderer:
		return TEXT("flushing_renderer");
	case EAcWorldHibernateRendererPhase::DrainingPools:
		return TEXT("draining_pools");
	case EAcWorldHibernateRendererPhase::Hibernated:
		return TEXT("hibernated");
	default:
		return TEXT("unknown");
	}
}

static void RunStatusOnlyHibernateCommand(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (!Bridge)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_STATUS_ONLY refused: no bridge subsystem in this world"));
		return;
	}
	if (Arguments.Num() > 0)
	{
		const FString& Arg = Arguments[0];
		TOptional<bool> RequestedState;
		if (Arg == TEXT("1") || Arg.Equals(TEXT("on"), ESearchCase::IgnoreCase)
			|| Arg.Equals(TEXT("true"), ESearchCase::IgnoreCase))
		{
			RequestedState = true;
		}
		else if (Arg == TEXT("0") || Arg.Equals(TEXT("off"), ESearchCase::IgnoreCase)
			|| Arg.Equals(TEXT("false"), ESearchCase::IgnoreCase))
		{
			RequestedState = false;
		}
		else if (!Arg.Equals(TEXT("status"), ESearchCase::IgnoreCase))
		{
			Output.Log(ELogVerbosity::Warning, TEXT("Usage: ac.StatusOnly.Hibernate [0|1|status] [delay_seconds]"));
			return;
		}

		if (RequestedState.IsSet())
		{
			const float DelaySeconds = Arguments.Num() > 1 ? FMath::Clamp(FCString::Atof(*Arguments[1]), 0.0f, 600.0f) : 0.0f;
			if (DelaySeconds > 0.0f)
			{
				const bool bTargetState = *RequestedState;
				const TWeakObjectPtr<UAcBridgeSubsystem> WeakBridge(Bridge);
				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda([WeakBridge, bTargetState](float)
					{
						if (UAcBridgeSubsystem* LiveBridge = WeakBridge.Get())
						{
							LiveBridge->SetWorldPresentationHibernated(bTargetState);
						}
						return false;
					}),
					DelaySeconds);
				Output.Logf(TEXT("AC_STATUS_ONLY scheduled hibernated=%d delay_s=%.1f"), bTargetState ? 1 : 0, DelaySeconds);
				return;
			}
			Bridge->SetWorldPresentationHibernated(*RequestedState);
		}
	}
	const FAcVideoMemoryReading Vram = AcVideoMemory::Read();
	const double UsageMb = Vram.IsValid() ? static_cast<double>(Vram.UsageBytes) / (1024.0 * 1024.0) : -1.0;
	const double BudgetMb = Vram.IsValid() ? static_cast<double>(Vram.BudgetBytes) / (1024.0 * 1024.0) : -1.0;
	Output.Logf(TEXT("AC_STATUS_ONLY hibernated=%d phase=%s vram_mb=%.1f budget_mb=%.1f"),
		Bridge->IsWorldPresentationHibernated() ? 1 : 0,
		DescribeHibernatePhase(Bridge->GetWorldHibernateRendererPhase()),
		UsageMb, BudgetMb);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GStatusOnlyHibernateCommand(
	TEXT("ac.StatusOnly.Hibernate"),
	TEXT("Hibernate or restore 3D world presentation while keeping sim, network, UI and Decal alive: ac.StatusOnly.Hibernate [0|1|status] [delay_seconds]."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunStatusOnlyHibernateCommand));

void UAcBridgeSubsystem::SetWorldPresentationHibernated(bool bHibernated)
{
	if (bHibernated == bWorldPresentationHibernated)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (bHibernated)
	{
		bWorldPresentationHibernated = true;

		if (UAcTeleportGate* TeleportGate = GetDomain<UAcTeleportGate>())
		{
			TeleportGate->OnWorldPresentationHibernated();
		}
		if (UAcOverlayComposite* Overlay = GetDomain<UAcOverlayComposite>())
		{
			Overlay->SuspendOverlayTexture();
		}

		int32 HibernatedDomains = 0;
		for (int32 Index = Domains.Num() - 1; Index >= 0; --Index)
		{
			UAcDomain* Domain = Domains[Index];
			if (Domain && Domain->IsWorldPresentationDomain())
			{
				Domain->OnWorldPresentationHibernated();
				++HibernatedDomains;
			}
		}
		if (Mirror)
		{
			Mirror->FinalizeActorRetires(0, true);
		}
		if (AssetLibrary)
		{
			AssetLibrary->FlushWorldPresentationCaches();
		}

		int32 EvictedRuntimeEntries = 0;
		if (RuntimeContentCache)
		{
			EvictedRuntimeEntries += RuntimeContentCache->FlushForHibernation();
		}
		if (RuntimeSkeletalCache)
		{
			EvictedRuntimeEntries += RuntimeSkeletalCache->FlushForHibernation();
		}
		if (RuntimeEnvCellCache)
		{
			EvictedRuntimeEntries += RuntimeEnvCellCache->FlushForHibernation();
		}
		if (RuntimeParticleCache)
		{
			EvictedRuntimeEntries += RuntimeParticleCache->FlushForHibernation();
		}
		if (RuntimeCelestialArtCache)
		{
			EvictedRuntimeEntries += RuntimeCelestialArtCache->FlushForHibernation();
		}

		if (HibernateRenderer)
		{
			HibernateRenderer->BeginHibernate(World);
		}

		const FAcVideoMemoryReading Vram = AcVideoMemory::Read();
		const double UsageMb = Vram.IsValid() ? static_cast<double>(Vram.UsageBytes) / (1024.0 * 1024.0) : -1.0;
		UE_LOG(LogAcBridge, Log,
			TEXT("World presentation hibernated: domains=%d runtime_evicted=%d vram_mb=%.1f"),
			HibernatedDomains, EvictedRuntimeEntries, UsageMb);
		return;
	}

	bWorldPresentationHibernated = false;
	if (HibernateRenderer)
	{
		HibernateRenderer->EndHibernate(World);
	}
	if (AssetLibrary)
	{
		AssetLibrary->ResumeWorldPresentationCaches();
	}
	if (Streamer)
	{
		Streamer->OnWorldPresentationResumed();
	}

	const FAcVideoMemoryReading Vram = AcVideoMemory::Read();
	const double UsageMb = Vram.IsValid() ? static_cast<double>(Vram.UsageBytes) / (1024.0 * 1024.0) : -1.0;
	UE_LOG(LogAcBridge, Log, TEXT("World presentation resumed: vram_mb=%.1f"), UsageMb);
}

EAcWorldHibernateRendererPhase UAcBridgeSubsystem::GetWorldHibernateRendererPhase() const
{
	return HibernateRenderer ? HibernateRenderer->GetPhase() : EAcWorldHibernateRendererPhase::Active;
}
