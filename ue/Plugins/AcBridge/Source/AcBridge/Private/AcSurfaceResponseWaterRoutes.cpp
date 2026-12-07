// Water rain-route ownership, transfer, impact draining, and surface registration.
// UAcSurfaceResponseDomain is declared once in the public header and implemented across
// several translation units; this file carries the ADR 0031 water rain-route ownership/transfer system and typed surface-response registration. Pure code motion split out of
// AcSurfaceResponseDomain.cpp -- behavior is unchanged.

#include "AcSurfaceResponseDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcWeatherDomain.h"
#include "AcWorldStreamer.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSurfaceMath.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

namespace
{
	constexpr int32 MaxWaterRainRouteConsumedIdsV1 = 128;

	FString GDevelopmentWaterArtifactDirectory;
	FAutoConsoleVariableRef CVarDevelopmentWaterArtifactDirectory(
		TEXT("ac.environment.WaterArtifactDirectory"), GDevelopmentWaterArtifactDirectory,
		TEXT("Development-only directory containing water_index.acwb, water_tiles.acwt, and "
			"water_masks.acwm. Empty leaves route ownership to the ADR 0031 provider."));
}

uint64 UAcSurfaceResponseDomain::AllocateWaterRainRouteGeneration()
{
	const uint64 Result = NextWaterRainRouteGeneration++;
	if (Result == 0 || NextWaterRainRouteGeneration == 0)
	{
		UE_LOG(LogAcWeather, Fatal, TEXT("water rain route generation exhausted"));
	}
	return Result;
}

void UAcSurfaceResponseDomain::MaintainWaterRainRouteCursors(
	double CanonicalWeatherSeconds)
{
	constexpr double ConsumerHorizonSecondsV1 = 2.0;
	if (!FMath::IsFinite(CanonicalWeatherSeconds) || CanonicalWeatherSeconds < 0.0)
	{
		return;
	}
	if (CanonicalWeatherSeconds < LastWaterRainRouteWeatherSeconds)
	{
		WaterRainRouteCursors.Reset();
		++WaterRainCursorWindowRevision;
	}
	LastWaterRainRouteWeatherSeconds = CanonicalWeatherSeconds;
	const FAcRainImpactFrame* ImpactFrame = Weather ? &Weather->GetRainImpactFrame() : nullptr;
	for (auto It = WaterRainRouteCursors.CreateIterator(); It; ++It)
	{
		FWaterRainRouteCursorV1& Cursor = It.Value();
		if (ImpactFrame && ImpactFrame->ImpactEpoch > Cursor.ImpactEpoch)
		{
			Cursor.ImpactEpoch = ImpactFrame->ImpactEpoch;
			Cursor.LastConsumedImpactId = 0;
			Cursor.ConsumedImpactIds.Reset();
			++WaterRainCursorWindowRevision;
		}
		else if (ImpactFrame && ImpactFrame->ImpactEpoch == Cursor.ImpactEpoch)
		{
			if (ImpactFrame->OldestImpactId == 0)
			{
				if (Cursor.LastConsumedImpactId != 0) { ++WaterRainCursorWindowRevision; }
				Cursor.LastConsumedImpactId = 0;
				Cursor.ConsumedImpactIds.Reset();
			}
			else
			{
				for (auto Consumed = Cursor.ConsumedImpactIds.CreateIterator(); Consumed; ++Consumed)
				{
					if (*Consumed < ImpactFrame->OldestImpactId)
					{
						Consumed.RemoveCurrent();
					}
				}
			}
		}
		if (!Cursor.bActive && Cursor.InactiveSinceWeatherSeconds >= 0.0 &&
			CanonicalWeatherSeconds >=
				Cursor.InactiveSinceWeatherSeconds + ConsumerHorizonSecondsV1)
		{
			It.RemoveCurrent();
			++WaterRainCursorWindowRevision;
		}
	}
}

bool UAcSurfaceResponseDomain::RegisterWaterRainRoute(
	const FAcWaterMaskArtifact& Acwm, const FAcWaterDigest& OwnershipRegionId,
	EAcWaterRainRouteV1 Renderer, FWaterRainRouteHandleV1& OutHandle)
{
	constexpr int32 MaxWaterRainRouteRegionsV1 = 4096;
	OutHandle = {};
	if (OwnershipRegionId.IsZero() || !Acwm.ContainsRegion(OwnershipRegionId))
	{
		return false;
	}
	const FWaterRainRouteKeyV1 Key{Acwm.GetArtifactIdentity(), OwnershipRegionId};
	FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	if (Cursor == nullptr)
	{
		if (WaterRainRouteCursors.Num() >= MaxWaterRainRouteRegionsV1) { return false; }
		Cursor = &WaterRainRouteCursors.Add(Key);
		++WaterRainCursorWindowRevision;
	}
	if (Cursor->bActive)
	{
		if (Cursor->Renderer != Renderer) { return false; }
		OutHandle = {Key.AcwmArtifactIdentity, Key.OwnershipRegionId,
			Cursor->RouteGeneration, Renderer};
		return true;
	}
	Cursor->RouteGeneration = AllocateWaterRainRouteGeneration();
	Cursor->bActive = true;
	Cursor->Renderer = Renderer;
	Cursor->InactiveSinceWeatherSeconds = -1.0;
	OutHandle = {Key.AcwmArtifactIdentity, Key.OwnershipRegionId,
		Cursor->RouteGeneration, Renderer};
	return true;
}

bool UAcSurfaceResponseDomain::RegisterTerrainDerivedWaterRainRoute(
	const FAcWaterDigest& AcwmArtifactIdentity, const FAcWaterDigest& OwnershipRegionId,
	FWaterRainRouteHandleV1& OutHandle)
{
	constexpr int32 MaxWaterRainRouteRegionsV1 = 4096;
	OutHandle = {};
	if (AcwmArtifactIdentity.IsZero() || OwnershipRegionId.IsZero() || !WaterRainMasks ||
		!(WaterRainMasks->GetArtifactIdentity() == AcwmArtifactIdentity) ||
		WaterRainMasks->ContainsRegion(OwnershipRegionId))
	{
		// No live ACWM, a stale identity, or an id that IS an ACWM region (that one has a
		// configured Classic route and must go through TransferConfiguredWaterRainRoute).
		return false;
	}
	const FWaterRainRouteKeyV1 Key{AcwmArtifactIdentity, OwnershipRegionId};
	FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	if (Cursor == nullptr)
	{
		if (WaterRainRouteCursors.Num() >= MaxWaterRainRouteRegionsV1) { return false; }
		Cursor = &WaterRainRouteCursors.Add(Key);
		++WaterRainCursorWindowRevision;
	}
	if (Cursor->bActive)
	{
		return false; // one live owner per derived region; the caller preflights registrations
	}
	Cursor->RouteGeneration = AllocateWaterRainRouteGeneration();
	Cursor->bActive = true;
	Cursor->Renderer = EAcWaterRainRouteV1::DedicatedWater;
	Cursor->InactiveSinceWeatherSeconds = -1.0;
	OutHandle = {Key.AcwmArtifactIdentity, Key.OwnershipRegionId,
		Cursor->RouteGeneration, EAcWaterRainRouteV1::DedicatedWater};
	return true;
}

bool UAcSurfaceResponseDomain::TransferWaterRainRoute(
	const FWaterRainRouteHandleV1& FrozenHandle, EAcWaterRainRouteV1 NewRenderer,
	FWaterRainRouteHandleV1& OutHandle)
{
	const FWaterRainRouteKeyV1 Key{
		FrozenHandle.AcwmArtifactIdentity, FrozenHandle.OwnershipRegionId};
	FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	if (Cursor == nullptr || !Cursor->bActive ||
		Cursor->RouteGeneration != FrozenHandle.RouteGeneration ||
		Cursor->Renderer != FrozenHandle.Renderer)
	{
		return false;
	}
	Cursor->bActive = false; // freeze the old handle before enabling the replacement
	Cursor->RouteGeneration = AllocateWaterRainRouteGeneration();
	Cursor->Renderer = NewRenderer;
	Cursor->bActive = true;
	Cursor->InactiveSinceWeatherSeconds = -1.0;
	OutHandle = {Key.AcwmArtifactIdentity, Key.OwnershipRegionId,
		Cursor->RouteGeneration, NewRenderer};
	return true;
}

bool UAcSurfaceResponseDomain::TransferConfiguredWaterRainRoute(
	const FAcWaterDigest& OwnershipRegionId, EAcWaterRainRouteV1 NewRenderer,
	FWaterRainRouteHandleV1& OutHandle)
{
	FWaterRainRouteHandleV1* Current = ClassicWaterRainRouteHandles.Find(OwnershipRegionId);
	if (!Current || !TransferWaterRainRoute(*Current, NewRenderer, OutHandle))
	{
		return false;
	}
	*Current = OutHandle;
	return true;
}

bool UAcSurfaceResponseDomain::RestoreConfiguredWaterRainRouteToClassic(
	const FAcWaterDigest& OwnershipRegionId, FWaterRainRouteHandleV1& OutHandle)
{
	OutHandle = {};
	if (!WaterRainMasks)
	{
		return false;
	}
	if (!WaterRainMasks->ContainsRegion(OwnershipRegionId))
	{
		// Candidate replacement may remove a former region before its staged surface
		// is released. There is no route to restore in the new configuration.
		return true;
	}
	if (FWaterRainRouteHandleV1* Current =
		ClassicWaterRainRouteHandles.Find(OwnershipRegionId))
	{
		if (Current->Renderer == EAcWaterRainRouteV1::TerrainClassic)
		{
			OutHandle = *Current;
			return true;
		}
		if (!TransferWaterRainRoute(
				*Current, EAcWaterRainRouteV1::TerrainClassic, OutHandle))
		{
			return false;
		}
		*Current = OutHandle;
		return true;
	}
	if (!RegisterWaterRainRoute(*WaterRainMasks, OwnershipRegionId,
			EAcWaterRainRouteV1::TerrainClassic, OutHandle))
	{
		return false;
	}
	ClassicWaterRainRouteHandles.Add(OwnershipRegionId, OutHandle);
	return true;
}

bool UAcSurfaceResponseDomain::CanRestoreConfiguredWaterRainRouteToClassic(
	const FAcWaterDigest& OwnershipRegionId) const
{
	if (!WaterRainMasks)
	{
		return false;
	}
	if (!WaterRainMasks->ContainsRegion(OwnershipRegionId))
	{
		return true;
	}
	const FWaterRainRouteHandleV1* Current =
		ClassicWaterRainRouteHandles.Find(OwnershipRegionId);
	if (!Current)
	{
		return false;
	}
	if (Current->Renderer == EAcWaterRainRouteV1::TerrainClassic)
	{
		return true;
	}
	const FWaterRainRouteKeyV1 Key{
		Current->AcwmArtifactIdentity, Current->OwnershipRegionId};
	const FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	return Cursor && Cursor->bActive &&
		Cursor->RouteGeneration == Current->RouteGeneration &&
		Cursor->Renderer == Current->Renderer;
}

bool UAcSurfaceResponseDomain::EmergencySetConfiguredWaterRainRouteOwner(
	const FAcWaterDigest& OwnershipRegionId, EAcWaterRainRouteV1 NewRenderer,
	FWaterRainRouteHandleV1& OutHandle)
{
	OutHandle = {};
	FWaterRainRouteHandleV1* Current =
		ClassicWaterRainRouteHandles.Find(OwnershipRegionId);
	if (!Current)
	{
		return false;
	}
	const FWaterRainRouteKeyV1 Key{
		Current->AcwmArtifactIdentity, Current->OwnershipRegionId};
	FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	if (!Cursor)
	{
		return false;
	}
	Cursor->bActive = false;
	Cursor->RouteGeneration = AllocateWaterRainRouteGeneration();
	Cursor->Renderer = NewRenderer;
	Cursor->bActive = true;
	Cursor->InactiveSinceWeatherSeconds = -1.0;
	OutHandle = {Key.AcwmArtifactIdentity, Key.OwnershipRegionId,
		Cursor->RouteGeneration, NewRenderer};
	*Current = OutHandle;
	return true;
}

bool UAcSurfaceResponseDomain::UnregisterWaterRainRoute(
	const FWaterRainRouteHandleV1& Handle)
{
	const FWaterRainRouteKeyV1 Key{Handle.AcwmArtifactIdentity, Handle.OwnershipRegionId};
	FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	if (Cursor == nullptr) { return true; }
	if (!Cursor->bActive) { return true; }
	if (Cursor->RouteGeneration != Handle.RouteGeneration || Cursor->Renderer != Handle.Renderer)
	{
		return false;
	}
	Cursor->bActive = false;
	Cursor->RouteGeneration = AllocateWaterRainRouteGeneration();
	Cursor->InactiveSinceWeatherSeconds = LastWaterRainRouteWeatherSeconds;
	return true;
}

bool UAcSurfaceResponseDomain::TryConsumeWaterRainImpact(
	const FAcWaterMaskArtifact& Acwm, const FWaterRainRouteHandleV1& Handle,
	const FAcRainImpactEventV1& Impact)
{
	if (!(Handle.AcwmArtifactIdentity == Acwm.GetArtifactIdentity())) { return false; }
	FAcWaterDigest ResolvedRegion;
	if (!Acwm.ResolveOwnershipRegion(Impact.AbsolutePositionCm, ResolvedRegion) ||
		!(ResolvedRegion == Handle.OwnershipRegionId))
	{
		return false;
	}
	const FWaterRainRouteKeyV1 Key{Handle.AcwmArtifactIdentity, Handle.OwnershipRegionId};
	FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	if (Cursor == nullptr || !Cursor->bActive ||
		Cursor->RouteGeneration != Handle.RouteGeneration || Cursor->Renderer != Handle.Renderer ||
		!Impact.bValid || Impact.ImpactEpoch == 0 || Impact.ImpactId == 0)
	{
		return false;
	}
	if (Impact.ImpactEpoch < Cursor->ImpactEpoch) { return false; }
	if (Cursor->ImpactEpoch != Impact.ImpactEpoch)
	{
		Cursor->ImpactEpoch = Impact.ImpactEpoch;
		Cursor->LastConsumedImpactId = 0;
		Cursor->ConsumedImpactIds.Reset();
		++WaterRainCursorWindowRevision;
	}
	if (Cursor->ConsumedImpactIds.Contains(Impact.ImpactId) ||
		Cursor->ConsumedImpactIds.Num() >= MaxWaterRainRouteConsumedIdsV1)
	{
		return false;
	}
	Cursor->ConsumedImpactIds.Add(Impact.ImpactId);
	Cursor->LastConsumedImpactId = FMath::Max(
		Cursor->LastConsumedImpactId, Impact.ImpactId);
	++WaterRainCursorWindowRevision;
	return true;
}

bool UAcSurfaceResponseDomain::IsWaterRainImpactSubmitted(
	const FWaterRainRouteHandleV1& Handle, const FAcRainImpactEventV1& Impact) const
{
	const FWaterRainRouteKeyV1 Key{Handle.AcwmArtifactIdentity, Handle.OwnershipRegionId};
	const FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key);
	return Cursor != nullptr && Cursor->bActive &&
		Cursor->RouteGeneration == Handle.RouteGeneration &&
		Cursor->Renderer == Handle.Renderer && Impact.bValid &&
		Impact.ImpactEpoch == Cursor->ImpactEpoch && Impact.ImpactId != 0 &&
		Cursor->ConsumedImpactIds.Contains(Impact.ImpactId);
}

bool UAcSurfaceResponseDomain::DrainWaterRainImpacts(
	const FWaterRainRouteHandleV1& Handle, float RegionBaseZcm, float SurfaceBandCm,
	int32& InOutRemainingBudget, TArray<FAcRainImpactEventV1>& OutNewImpacts)
{
	OutNewImpacts.Reset();
	if (!WaterRainMasks || Weather == nullptr || InOutRemainingBudget <= 0 ||
		Handle.Renderer != EAcWaterRainRouteV1::DedicatedWater)
	{
		return false;
	}
	const double Now = static_cast<double>(Weather->GetWeatherClockSeconds());
	const FAcRainImpactFrame& Frame = Weather->GetRainImpactFrame();
	// Newest first (events append in ascending ImpactId), so the frame budget keeps the most
	// recent landings when it is exhausted.
	for (int32 Index = Frame.Events.Num() - 1;
		Index >= 0 && InOutRemainingBudget > 0; --Index)
	{
		const FAcRainImpactEventV1& Impact = Frame.Events[Index];
		if (!Impact.bValid || Now < Impact.LandingWeatherSeconds ||
			Now >= Impact.ExpireWeatherSeconds)
		{
			continue;
		}
		// Base-surface band admission MUST precede the consume so an out-of-band landing does not
		// advance the cursor (it stays drainable while still live).
		if (FMath::Abs(static_cast<float>(Impact.AbsolutePositionCm.Z) - RegionBaseZcm) >
			SurfaceBandCm)
		{
			continue;
		}
		// TryConsumeWaterRainImpact resolves the region, checks it matches the handle, and dedups
		// exactly-once; it returns true only on a newly consumed event.
		if (!TryConsumeWaterRainImpact(*WaterRainMasks, Handle, Impact))
		{
			continue;
		}
		OutNewImpacts.Add(Impact);
		--InOutRemainingBudget;
	}
	return true;
}

void UAcSurfaceResponseDomain::ClearClassicWaterRainRoutes()
{
	for (const TPair<FAcWaterDigest, FWaterRainRouteHandleV1>& Pair :
		ClassicWaterRainRouteHandles)
	{
		UnregisterWaterRainRoute(Pair.Value);
	}
	ClassicWaterRainRouteHandles.Reset();
	WaterRainMasks.Reset();
	bWaterRainRoutesNeedRegistration = false;
	// The surface-response registry is owned by Water's lifecycle (it unregisters each handle
	// in ReleaseStagedLandblock). Do NOT clear it here: this runs on candidate replacement and
	// development route reload, either of which can keep dedicated actors alive.
}

bool UAcSurfaceResponseDomain::RegisterWaterSurfaceV1(
	const FWaterSurfaceRegistrationDescV1& Desc, FWaterSurfaceResponseHandleV1& OutHandle)
{
	constexpr int32 MaxWaterSurfaceRegistrationsV1 = 4096;
	OutHandle = {};
	if (Desc.AcwmArtifactIdentity.IsZero() || Desc.OwnershipRegionId.IsZero() ||
		Desc.OwnerEpoch == 0 || !Desc.bResponseMaterialValid || !Desc.RainRouteCursor.IsValid())
	{
		return false;
	}
	const FWaterRainRouteKeyV1 Key{Desc.AcwmArtifactIdentity, Desc.OwnershipRegionId};
	// Exactly one live handle per (region, owner epoch): a duplicate fails (ADR 0031:482-489).
	// Only one candidate/ACWM is live at a time and region ids are content-addressed, so this
	// also enforces one live handle per logical region.
	if (WaterSurfaceRegistrations.Contains(Key))
	{
		return false;
	}
	if (WaterSurfaceRegistrations.Num() >= MaxWaterSurfaceRegistrationsV1)
	{
		return false;
	}
	const uint64 Serial = NextWaterSurfaceRegistrationSerial++;
	if (Serial == 0 || NextWaterSurfaceRegistrationSerial == 0)
	{
		UE_LOG(LogAcWeather, Fatal, TEXT("water surface registration serial exhausted"));
	}
	FWaterSurfaceRegistrationV1& Registration = WaterSurfaceRegistrations.Add(Key);
	++WaterRainCursorWindowRevision;
	Registration.OwnerEpoch = Desc.OwnerEpoch;
	Registration.RegistrationSerial = Serial;
	Registration.StreamGeneration = Desc.StreamGeneration;
	Registration.PresentationGeneration = Desc.PresentationGeneration;
	Registration.ProviderCandidateId = Desc.ProviderCandidateId;
	Registration.PackId = Desc.PackId;
	Registration.RainRouteCursor = Desc.RainRouteCursor;
	OutHandle.AcwmArtifactIdentity = Desc.AcwmArtifactIdentity;
	OutHandle.OwnershipRegionId = Desc.OwnershipRegionId;
	OutHandle.OwnerEpoch = Desc.OwnerEpoch;
	OutHandle.RegistrationSerial = Serial;
	OutHandle.StreamGeneration = Desc.StreamGeneration;
	OutHandle.PresentationGeneration = Desc.PresentationGeneration;
	OutHandle.EnvironmentStateGeneration = Desc.EnvironmentStateGeneration;
	OutHandle.RainRouteCursor = Desc.RainRouteCursor;
	return true;
}

bool UAcSurfaceResponseDomain::UnregisterWaterSurfaceV1(
	const FWaterSurfaceResponseHandleV1& Handle)
{
	const FWaterRainRouteKeyV1 Key{Handle.AcwmArtifactIdentity, Handle.OwnershipRegionId};
	const FWaterSurfaceRegistrationV1* Registration = WaterSurfaceRegistrations.Find(Key);
	if (Registration == nullptr)
	{
		return true; // idempotent
	}
	if (Registration->OwnerEpoch != Handle.OwnerEpoch ||
		Registration->RegistrationSerial != Handle.RegistrationSerial)
	{
		// Stale unregister: a newer owner epoch/serial holds this region. Ignore it.
		return true;
	}
	WaterSurfaceRegistrations.Remove(Key);
	++WaterRainCursorWindowRevision;
	return true;
}

bool UAcSurfaceResponseDomain::HasWaterSurfaceRegistration(
	const FAcWaterDigest& AcwmArtifactIdentity,
	const FAcWaterDigest& OwnershipRegionId) const
{
	return WaterSurfaceRegistrations.Contains(
		FWaterRainRouteKeyV1{AcwmArtifactIdentity, OwnershipRegionId});
}

bool UAcSurfaceResponseDomain::GetWaterSurfaceRainCursorWindow(
	const FWaterSurfaceResponseHandleV1& Handle,
	uint64& OutImpactEpoch, uint64& OutLastImpactId) const
{
	OutImpactEpoch = 0;
	OutLastImpactId = 0;
	const FWaterRainRouteKeyV1 Key{Handle.AcwmArtifactIdentity, Handle.OwnershipRegionId};
	const FWaterSurfaceRegistrationV1* Registration = WaterSurfaceRegistrations.Find(Key);
	if (Registration == nullptr || Registration->OwnerEpoch != Handle.OwnerEpoch ||
		Registration->RegistrationSerial != Handle.RegistrationSerial)
	{
		return false;
	}
	if (const FWaterRainRouteCursorV1* Cursor = WaterRainRouteCursors.Find(Key))
	{
		OutImpactEpoch = Cursor->ImpactEpoch;
		OutLastImpactId = Cursor->LastConsumedImpactId;
	}
	return true;
}

bool UAcSurfaceResponseDomain::RegisterConfiguredClassicWaterRainRoutes(FString& OutError)
{
	OutError.Reset();
	bWaterRainRoutesNeedRegistration = false; // one attempt per configuration/epoch edge
	if (!WaterRainMasks)
	{
		OutError = TEXT("no validated ACWM is configured");
		return false;
	}
	TArray<FAcWaterDigest> RegionIds;
	WaterRainMasks->GetRegionIds(RegionIds);
	if (RegionIds.IsEmpty())
	{
		OutError = TEXT("validated ACWM exposes no ownership regions");
		return false;
	}
	for (const TPair<FAcWaterDigest, FWaterRainRouteHandleV1>& Pair :
		ClassicWaterRainRouteHandles)
	{
		UnregisterWaterRainRoute(Pair.Value);
	}
	ClassicWaterRainRouteHandles.Reset();
	for (const FAcWaterDigest& RegionId : RegionIds)
	{
		FWaterRainRouteHandleV1 Handle;
		if (!RegisterWaterRainRoute(*WaterRainMasks, RegionId,
			EAcWaterRainRouteV1::TerrainClassic, Handle))
		{
			for (const TPair<FAcWaterDigest, FWaterRainRouteHandleV1>& Pair :
				ClassicWaterRainRouteHandles)
			{
				UnregisterWaterRainRoute(Pair.Value);
			}
			ClassicWaterRainRouteHandles.Reset();
			WaterRainMasks.Reset();
			OutError = TEXT("a Classic ownership-region route could not be registered");
			return false;
		}
		ClassicWaterRainRouteHandles.Add(RegionId, Handle);
	}
	return true;
}

bool UAcSurfaceResponseDomain::ConfigureClassicWaterRainRoutes(
	TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> Acwm,
	FString& OutError)
{
	if (!Acwm)
	{
		OutError = TEXT("validated ACWM is null");
		return false;
	}
	ClearClassicWaterRainRoutes();
	WaterRainMasks = MoveTemp(Acwm);
	bWaterRainRoutesNeedRegistration = true;
	return RegisterConfiguredClassicWaterRainRoutes(OutError);
}

void UAcSurfaceResponseDomain::ReloadDevelopmentWaterRainRoutes()
{
	if (GDevelopmentWaterArtifactDirectory.IsEmpty())
	{
		UE_LOG(LogAcWeather, Warning,
			TEXT("AC water route reload ignored: WaterArtifactDirectory is empty"));
		return;
	}
	// Reconfiguring Classic routes clobbers the shared rain cursor even for regions transferred
	// to DedicatedWater. Candidate replacement is safe because Water's inverse unregisters its
	// handles first; the dev reload does not, so defer it while any dedicated handle is live.
	if (HasLiveWaterSurfaceHandles())
	{
		UE_LOG(LogAcWeather, Warning,
			TEXT("AC water route reload deferred: dedicated water surfaces are live"));
		return;
	}
	const FString Directory = FPaths::ConvertRelativePathToFull(
		GDevelopmentWaterArtifactDirectory);
	TArray<uint8> Acwb;
	TArray<uint8> Acwt;
	TArray<uint8> Acwm;
	if (!FFileHelper::LoadFileToArray(Acwb,
		*FPaths::Combine(Directory, TEXT("water_index.acwb"))) ||
		!FFileHelper::LoadFileToArray(Acwt,
			*FPaths::Combine(Directory, TEXT("water_tiles.acwt"))) ||
		!FFileHelper::LoadFileToArray(Acwm,
			*FPaths::Combine(Directory, TEXT("water_masks.acwm"))))
	{
		UE_LOG(LogAcWeather, Error, TEXT("AC water route reload could not read %s"), *Directory);
		return;
	}
	FString Error;
	const TSharedPtr<const FAcWaterArtifactPair, ESPMode::ThreadSafe> Index =
		FAcWaterArtifactPair::Parse(Acwb, Acwt, Error);
	const TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> Masks = Index
		? FAcWaterMaskArtifact::Parse(*Index, Acwm, Error) : nullptr;
	if (!Masks || !ConfigureClassicWaterRainRoutes(Masks, Error))
	{
		UE_LOG(LogAcWeather, Error, TEXT("AC water route reload rejected: %s"), *Error);
		return;
	}
	UE_LOG(LogAcWeather, Log,
		TEXT("AC_ENVIRONMENT_P1_WATER_ROUTES PASS directory=%s regions=%d"),
		*Directory, ClassicWaterRainRouteHandles.Num());
}
