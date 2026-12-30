#include "AcWeatherExemptionAudit.h"

#include "AcSetupLightService.h"
#include "MaterialDomain.h"

#include "Components/MeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Logging/MessageLog.h"
#include "Logging/TokenizedMessage.h"
#include "Materials/Material.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

#include "AcBridgeLog.h"

// authored_roof_weather.EXTERIOR_GATE: the scalar an owner sets to 1 on the wrapper it binds.
static const FName ExteriorGate(TEXT("AuthoredExterior"));

FString AcMaterialWeatherExemption::Get(const UMaterial& Material)
{
#if WITH_METADATA
	if (UPackage* Package = Material.GetPackage())
	{
		return Package->GetMetaData().GetValue(&Material, Key);
	}
#endif
	return FString();
}

bool AcMaterialWeatherExemption::IsGoverned(const UMaterial& Material)
{
	const EBlendMode Blend = Material.GetBlendMode();
	return Material.MaterialDomain == MD_Surface && (Blend == BLEND_Opaque || Blend == BLEND_Masked) &&
		!Material.GetShadingModels().HasOnlyShadingModel(MSM_Unlit);
}

bool AcMaterialWeatherExemption::ClaimsInterior(FStringView Exemption)
{
	return Exemption == TEXTVIEW("Exempt:interior");
}

void FAcWeatherExemptionAudit::Tick(const UWorld& World, double NowSeconds)
{
#if WITH_METADATA
	if (Pending.IsEmpty())
	{
		if (NowSeconds < NextSweepSeconds)
		{
			return;
		}
		NextSweepSeconds = NowSeconds + SweepIntervalSeconds;
		for (TActorIterator<AActor> It(&World); It; ++It)
		{
			if (UAcSetupLightService::IsPlacement(**It))
			{
				Pending.Add(*It);
			}
		}
	}
	const double Deadline = FPlatformTime::Seconds() + SliceSeconds;
	while (!Pending.IsEmpty() && FPlatformTime::Seconds() < Deadline)
	{
		if (const AActor* Actor = Pending.Pop(EAllowShrinking::No).Get())
		{
			CheckActor(*Actor);
		}
	}
#endif
}

const FAcWeatherExemptionAudit::FMasterFacts& FAcWeatherExemptionAudit::FactsOf(UMaterial& Master)
{
	const FObjectKey MasterKey(&Master);
	if (const FMasterFacts* Known = Facts.Find(MasterKey))
	{
		return *Known;
	}
	FMasterFacts Read;
	if (!AcMaterialWeatherExemption::IsGoverned(Master))
	{
		return Facts.Add(MasterKey, Read);
	}
	Read.bClaimsInterior = AcMaterialWeatherExemption::ClaimsInterior(AcMaterialWeatherExemption::Get(Master));
	float Gate = 0.0f;
	Read.bExteriorGated = Master.GetScalarParameterValue(ExteriorGate, Gate);
	return Facts.Add(MasterKey, Read);
}

// The placement's retail model, as the streamer stamps it on a static's components (AcSource_0x...).
static FString SourceModelOf(const AActor& Actor)
{
	TInlineComponentArray<UActorComponent*> Components(&Actor);
	for (const UActorComponent* Component : Components)
	{
		for (const FName Tag : Component->ComponentTags)
		{
			if (Tag.ToString().StartsWith(TEXT("AcSource_")))
			{
				return Tag.ToString();
			}
		}
	}
	return TEXT("a mirrored object");
}

static FString DescribePlacement(const AActor& Actor, const UMeshComponent& Mesh, bool bOutdoor)
{
	return FString::Printf(TEXT("%s, %s on %s, %s, at %s"), *SourceModelOf(Actor), *Mesh.GetName(), *Actor.GetName(),
		bOutdoor ? TEXT("outdoors") : TEXT("indoors"), *Actor.GetActorLocation().ToString());
}

// The log line keeps its grep-able "<kind>: <master> <problem>" shape for agents. In the editor the finding
// also goes to the PIE page of the Message Log, which the editor announces when the session ends ("Errors/warnings
// reported while playing in editor", Show Message Log), with the master as a link that opens the asset.
static void Report(const TCHAR* Kind, const UMaterial& Master, const FString& Problem)
{
	UE_LOG(LogAcWeather, Warning, TEXT("%s: %s %s"), Kind, *Master.GetPathName(), *Problem);
#if WITH_EDITOR
	if (GIsEditor)
	{
		FMessageLog(TEXT("PIE")).SuppressLoggingToOutputLog(true).Warning()
			->AddToken(FTextToken::Create(FText::FromString(FString(Kind) + TEXT(":"))))
			->AddToken(FAssetNameToken::Create(Master.GetPathName()))
			->AddToken(FTextToken::Create(FText::FromString(Problem)));
	}
#endif
}

void FAcWeatherExemptionAudit::CheckActor(const AActor& Actor)
{
	const bool bOutdoor = UAcSetupLightService::IsOutdoorPlacement(Actor);
	TInlineComponentArray<UMeshComponent*> Meshes(&Actor);
	for (const UMeshComponent* Mesh : Meshes)
	{
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Worn = Mesh->GetMaterial(Slot);
			UMaterial* Master = Worn ? Worn->GetMaterial() : nullptr;
			if (!Master)
			{
				continue;
			}
			const FMasterFacts& MasterFacts = FactsOf(*Master);
			const FObjectKey MasterKey(Master);
			if (MasterFacts.bClaimsInterior && !ReportedExemptions.Contains(MasterKey))
			{
				ReportedExemptions.Add(MasterKey);
				Report(TEXT("weather exemption"), *Master, FString::Printf(TEXT("is %s, but a placed object wears it "
					"(%s). A placed Setup can stand anywhere, so compose its weather stage instead "
					"(material_weather_intent.exterior); unbound or roofed it stays dry (#4596)."),
					*AcMaterialWeatherExemption::Get(*Master), *DescribePlacement(Actor, *Mesh, bOutdoor)));
			}
			float Gate = 0.0f;
			if (bOutdoor && MasterFacts.bExteriorGated && Worn->GetScalarParameterValue(ExteriorGate, Gate) &&
				Gate < 0.5f && !ReportedUnbound.Contains(MasterKey))
			{
				ReportedUnbound.Add(MasterKey);
				Report(TEXT("weather binding"), *Master, FString::Printf(TEXT("stays dry on an outdoor placement (%s): "
					"the owner that drew the part must bind it to the placement's weather "
					"(UAcWorldStreamer::BindPlacedPartsWeather) (#4596)."), *DescribePlacement(Actor, *Mesh, bOutdoor)));
			}
		}
	}
}

bool FAcWeatherExemptionAudit::HasReportedExemption(const UMaterial& Master) const
{
	return ReportedExemptions.Contains(FObjectKey(&Master));
}

bool FAcWeatherExemptionAudit::HasReportedUnbound(const UMaterial& Master) const
{
	return ReportedUnbound.Contains(FObjectKey(&Master));
}
