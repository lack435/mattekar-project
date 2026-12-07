#include "AcWorldMaterialWeather.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialFunctionInterface.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

static const TCHAR* const ExemptPrefix = TEXT("Exempt:");
static const TCHAR* const WeatherFunctionPath = TEXT("/Game/Mattekar/RuntimeContent/MF_AcSurfaceWeather");

enum class EStageRouting : uint8
{
	None,     // no weather stage in the graph
	Dead,     // a stage that reaches no shading root
	Ungated,  // some stage path reaches a root without entering a SurfaceTierEnabled gate
	Gated,    // every stage path enters a SurfaceTierEnabled gate, one of them is shaded, and a
	          // SurfaceTierHigh gate sits on the stage (downstream of it, or feeding it)
	GatedWithoutHigh, // as Gated, but no SurfaceTierHigh gate touches the stage
};

AcWorldMaterialWeather::FConsumers::FConsumers(UMaterial& Material)
{
	for (int32 Property = 0; Property < MP_MAX; ++Property)
	{
		if (FExpressionInput* Input = Material.GetExpressionInputForProperty(static_cast<EMaterialProperty>(Property));
			Input && Input->Expression)
		{
			Links.Add(Input->Expression, FLink{nullptr, Input});
		}
	}
	for (UMaterialExpression* Expression : Material.GetExpressions())
	{
		if (!Expression) { continue; }
		for (FExpressionInputIterator It{Expression}; It; ++It)
		{
			if (It->Expression) { Links.Add(It->Expression, FLink{Expression, It.Input}); }
		}
	}
}

TArray<AcWorldMaterialWeather::FConsumers::FLink> AcWorldMaterialWeather::FConsumers::Find(
	const UMaterialExpression& Source) const
{
	TArray<FLink> Found;
	Links.MultiFind(&Source, Found);
	return Found;
}

bool AcWorldMaterialWeather::FConsumers::ReachesRoot(const UMaterialExpression& Source) const
{
	TArray<const UMaterialExpression*> Open{&Source};
	TSet<const UMaterialExpression*> Seen{&Source};
	while (!Open.IsEmpty())
	{
		for (const FLink& Link : Find(*Open.Pop()))
		{
			if (!Link.Owner) { return true; }
			if (!Seen.Contains(Link.Owner))
			{
				Seen.Add(Link.Owner);
				Open.Add(Link.Owner);
			}
		}
	}
	return false;
}

static bool EntersEnabledGate(const AcWorldMaterialWeather::FConsumers::FLink& Link)
{
	const auto* Gate = Cast<UMaterialExpressionStaticSwitchParameter>(Link.Owner);
	return Gate && Gate->ParameterName == TEXT("SurfaceTierEnabled") && Link.Input == &Gate->A;
}

bool AcWorldMaterialWeather::FConsumers::ReachesRootUngated(const UMaterialExpression& Source) const
{
	TArray<const UMaterialExpression*> Open{&Source};
	TSet<const UMaterialExpression*> Seen{&Source};
	while (!Open.IsEmpty())
	{
		for (const FLink& Link : Find(*Open.Pop()))
		{
			if (!Link.Owner) { return true; }
			if (!EntersEnabledGate(Link) && !Seen.Contains(Link.Owner))
			{
				Seen.Add(Link.Owner);
				Open.Add(Link.Owner);
			}
		}
	}
	return false;
}

static bool IsHighGate(const UMaterialExpression* Expression)
{
	const auto* Gate = Cast<UMaterialExpressionStaticSwitchParameter>(Expression);
	return Gate && Gate->ParameterName == TEXT("SurfaceTierHigh");
}

// Whether a SurfaceTierHigh gate feeds one of the stage's markers (terrain-style stages gate the
// weather function's own inputs: puddles, textured snow).
static bool HighGateFeedsStage(UMaterial& Material, const AcWorldMaterialWeather::FConsumers& Consumers,
	const TSet<const UMaterialExpression*>& Markers)
{
	for (UMaterialExpression* Expression : Material.GetExpressions())
	{
		if (!IsHighGate(Expression)) { continue; }
		TArray<const UMaterialExpression*> Open{Expression};
		TSet<const UMaterialExpression*> Seen{Expression};
		while (!Open.IsEmpty())
		{
			for (const AcWorldMaterialWeather::FConsumers::FLink& Link : Consumers.Find(*Open.Pop()))
			{
				if (!Link.Owner || Seen.Contains(Link.Owner)) { continue; }
				if (Markers.Contains(Link.Owner)) { return true; }
				Seen.Add(Link.Owner);
				Open.Add(Link.Owner);
			}
		}
	}
	return false;
}

static bool HasParameter(const UMaterial& Material, EMaterialParameterType Type, FName Name)
{
	TArray<FMaterialParameterInfo> Infos;
	TArray<FGuid> Ids;
	Material.GetAllParameterInfoOfType(Type, Infos, Ids);
	return Infos.ContainsByPredicate([Name](const FMaterialParameterInfo& Info) { return Info.Name == Name; });
}

static TArray<UMaterialExpression*> StageMarkers(UMaterial& Material)
{
	TArray<UMaterialExpression*> Markers;
	for (UMaterialExpression* Expression : Material.GetExpressions())
	{
		const auto* Strength = Cast<UMaterialExpressionScalarParameter>(Expression);
		const auto* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression);
		if ((Strength && Strength->ParameterName == TEXT("SurfaceResponseStrength")) ||
			(Call && Call->MaterialFunction && Call->MaterialFunction->GetPackage()->GetName() == WeatherFunctionPath))
		{
			Markers.Add(Expression);
		}
	}
	return Markers;
}

// Entering a SurfaceTierEnabled gate through its enabled pin closes a stage path; reaching a
// shading root any other way means the tier cannot switch the stage off.
static EStageRouting RouteStage(UMaterial& Material)
{
	const TArray<UMaterialExpression*> Markers = StageMarkers(Material);
	if (Markers.IsEmpty()) { return EStageRouting::None; }
	const AcWorldMaterialWeather::FConsumers Consumers(Material);
	TArray<const UMaterialExpression*> Open(Markers);
	const TSet<const UMaterialExpression*> MarkerSet(Open);
	TSet<const UMaterialExpression*> Seen(MarkerSet);
	bool bShaded = false;
	bool bHigh = false;
	while (!Open.IsEmpty())
	{
		for (const AcWorldMaterialWeather::FConsumers::FLink& Link : Consumers.Find(*Open.Pop()))
		{
			if (!Link.Owner) { return EStageRouting::Ungated; }
			if (EntersEnabledGate(Link))
			{
				bShaded = bShaded || Consumers.ReachesRoot(*Link.Owner);
				continue;
			}
			// High must switch the stage itself: entered through its enabled pin on a shaded path. The
			// stage may also feed the disabled pin (compose_wet_only's restrained Low response).
			if (!bHigh && IsHighGate(Link.Owner) &&
				Link.Input == &CastChecked<UMaterialExpressionStaticSwitchParameter>(Link.Owner)->A)
			{
				bHigh = Consumers.ReachesRoot(*Link.Owner);
			}
			if (!Seen.Contains(Link.Owner))
			{
				Seen.Add(Link.Owner);
				Open.Add(Link.Owner);
			}
		}
	}
	if (!bShaded) { return EStageRouting::Dead; }
	return bHigh || HighGateFeedsStage(Material, Consumers, MarkerSet) ?
		EStageRouting::Gated : EStageRouting::GatedWithoutHigh;
}

bool AcWorldMaterialWeather::IsInScope(const UMaterial& Material, FStringView PackagePath)
{
	if (!PackagePath.StartsWith(TEXT("/Game/Mattekar/Rendition/")) &&
		!PackagePath.StartsWith(TEXT("/Game/Mattekar/RuntimeContent/")))
	{
		return false;
	}
	return AcMaterialWeatherExemption::IsGoverned(Material);
}

bool AcWorldMaterialWeather::HasWeatherStage(UMaterial& Material)
{
	return !StageMarkers(Material).IsEmpty();
}

bool AcWorldMaterialWeather::HasTierGates(const UMaterial& Material)
{
	return HasParameter(Material, EMaterialParameterType::StaticSwitch, TEXT("SurfaceTierEnabled")) &&
		HasParameter(Material, EMaterialParameterType::StaticSwitch, TEXT("SurfaceTierHigh"));
}

FString AcWorldMaterialWeather::GetExemption(const UMaterial& Material)
{
	return AcMaterialWeatherExemption::Get(Material);
}

bool AcWorldMaterialWeather::IsValidExemptionReason(FStringView Reason)
{
	if (Reason.IsEmpty() || Reason.StartsWith(TEXT('-')) || Reason.EndsWith(TEXT('-')))
	{
		return false;
	}
	for (const TCHAR Character : Reason)
	{
		if (!FChar::IsLower(Character) && !FChar::IsDigit(Character) && Character != TEXT('-'))
		{
			return false;
		}
	}
	return true;
}

FString AcWorldMaterialWeather::Check(UMaterial& Material, FStringView PackagePath)
{
	if (!IsInScope(Material, PackagePath))
	{
		return FString();
	}
	const FString Path(PackagePath);
	const FString Exemption = GetExemption(Material);
	const EStageRouting Routing = RouteStage(Material);
	const bool bLiveStage = Routing != EStageRouting::None && Routing != EStageRouting::Dead;
	if (!Exemption.IsEmpty())
	{
		if (!Exemption.StartsWith(ExemptPrefix) ||
			!IsValidExemptionReason(FStringView(Exemption).RightChop(FCString::Strlen(ExemptPrefix))))
		{
			return FString::Printf(TEXT("%s has a malformed %s tag '%s'; expected Exempt:<reason> "
				"(lowercase words joined by '-')."), *Path, *ExemptionKey.ToString(), *Exemption);
		}
		if (bLiveStage)
		{
			return FString::Printf(TEXT("%s composes the weather stage but still declares %s; drop the "
				"stale exemption (material_weather_intent.clear)."), *Path, *Exemption);
		}
		return FString();
	}
	switch (Routing)
	{
	case EStageRouting::None:
		return FString::Printf(TEXT("%s is a lit world material with no weather stage. Either compose it "
			"(surface_weather_graph.compose_wet_only, or ComposeVegetationWeather for foliage) or declare "
			"why it stays dry with material_weather_intent.exempt(material, '<reason>') before saving "
			"(tag %s=Exempt:<reason>; interior, sheltered, emissive, glass, ...)"),
			*Path, *ExemptionKey.ToString());
	case EStageRouting::Dead:
		return FString::Printf(TEXT("%s has a weather stage that reaches none of its shading outputs, so it "
			"never gets wet. Recompose it (ComposeVegetationWeather recomposes an orphaned foliage film)."), *Path);
	case EStageRouting::Ungated:
		return FString::Printf(TEXT("%s shades its weather stage without passing a SurfaceTierEnabled gate, "
			"so the surface shader quality tier cannot switch it off. Recompose it with compose_wet_only or "
			"ComposeVegetationWeather."), *Path);
	case EStageRouting::GatedWithoutHigh:
		return FString::Printf(TEXT("%s has no SurfaceTierHigh gate on its weather stage, so the Low tier "
			"cannot drop the stage's expensive terms. Recompose it with compose_wet_only or "
			"ComposeVegetationWeather, then run authored_surface_tiers.py."), *Path);
	case EStageRouting::Gated:
		break;
	}
	return FString();
}

bool UAcWorldMaterialWeatherLibrary::SetWeatherExemption(UMaterial* Material, const FString& Reason)
{
	if (!Material || !AcWorldMaterialWeather::IsValidExemptionReason(Reason))
	{
		return false;
	}
	Material->GetPackage()->GetMetaData().SetValue(Material, AcWorldMaterialWeather::ExemptionKey,
		*(FString(ExemptPrefix) + Reason));
	Material->MarkPackageDirty();
	return true;
}

bool UAcWorldMaterialWeatherLibrary::ClearWeatherExemption(UMaterial* Material)
{
	if (!Material || AcWorldMaterialWeather::GetExemption(*Material).IsEmpty())
	{
		return false;
	}
	Material->GetPackage()->GetMetaData().RemoveValue(Material, AcWorldMaterialWeather::ExemptionKey);
	Material->MarkPackageDirty();
	return true;
}

FString UAcWorldMaterialWeatherLibrary::GetWeatherExemption(UMaterial* Material)
{
	return Material ? AcWorldMaterialWeather::GetExemption(*Material) : FString();
}

FString UAcWorldMaterialWeatherLibrary::CheckWorldMaterialWeather(UMaterial* Material, const FString& AssetPath)
{
	if (!Material)
	{
		return TEXT("no material");
	}
	Material->UpdateCachedExpressionData();
	return AcWorldMaterialWeather::Check(*Material, AssetPath);
}
