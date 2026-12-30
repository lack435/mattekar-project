#include "AcWeaponElementPlacement.h"

#include "AcEnvironmentPresentationState.h"
#include "AcWeaponElementRegistry.h"
#include "Containers/StaticArray.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

// The User parameters every element system reads (docs/weapon-element-effects.md).
static const FName AcBladeLengthParameter(TEXT("User.BladeLength"));
static const FName AcBladeHalfWidthParameter(TEXT("User.BladeHalfWidth"));
static const FName AcBladeHalfThicknessParameter(TEXT("User.BladeHalfThickness"));
static const FName AcIntensityParameter(TEXT("User.Intensity"));
// Optional: a system that does not declare it draws every weapon at full strength.
static const FName AcStrengthParameter(TEXT("User.Strength"));
static const FName AcWindParameter(TEXT("User.Wind"));
// Optional: a system that declares it takes the colour a table row names (alpha 1), or keeps its own (alpha 0).
static const FName AcTintParameter(TEXT("User.Tint"));
static const FName AcHeroAtParameter(TEXT("User.HeroAt"));
// Optional: a system that declares it is told where the hand is along the blade (0 the start, 1 the tip): below 0
// for a blade beyond the hand (a sword's guard between), about halfway for a bow held at its middle.
static const FName AcHandAtParameter(TEXT("User.HandAt"));
// Optional: a system that declares it is handed the ground's height under the weapon every frame.
static const FName AcGroundParameter(TEXT("User.Ground"));
// Optional (#3276): a system that declares it is handed the slope of that ground, so what lies on it lies flat on it.
static const FName AcGroundNormalParameter(TEXT("User.GroundNormal"));
// Optional: a system that declares it is handed the way the wielder faces every frame.
static const FName AcFacingParameter(TEXT("User.Facing"));
// Optional (#3276): a system that declares them is handed a nearby surface an arc could reach, and its wielder's last
// strike.
static const FName AcArcTargetParameter(TEXT("User.ArcTarget"));
static const FName AcHitParameter(TEXT("User.Hit"));
static const FName AcHitBoneParameter(TEXT("User.HitBone"));
static const FName AcRecentHitParameters[] = {TEXT("User.RecentHit0"), TEXT("User.RecentHit1"), TEXT("User.RecentHit2")};
static_assert(UE_ARRAY_COUNT(AcRecentHitParameters) == AcWeaponElement::RecentHitCount);
static const FName AcHitCriticalParameter(TEXT("User.HitCritical"));
// Optional (#3276): a system that declares them is handed where the blade touches a surface, and that surface's slope.
static const FName AcContactParameter(TEXT("User.Contact"));
static const FName AcContactNormalParameter(TEXT("User.ContactNormal"));
// Optional: a system that declares them roots its effect on the metal at each station (FBlade::Profile).
// Optional: a system that declares them can sit its effect on the retail hooks (FBlade::Hooks), as a glow card does.
static const FName AcHookCountParameter(TEXT("User.HookCount"));
static const TStaticArray<FName, AcWeaponElement::MaxBladeHooks> AcHookParameters = []
{
	TStaticArray<FName, AcWeaponElement::MaxBladeHooks> Names;
	for (int32 Hook = 0; Hook < AcWeaponElement::MaxBladeHooks; ++Hook)
	{
		Names[Hook] = FName(*FString::Printf(TEXT("User.Hook%d"), Hook));
	}
	return Names;
}();
// Optional: a system that declares them can string its effect across the gaps between the weapon's pieces
// (FBlade::BridgeStarts, BridgeEnds, and the landing span BridgeLefts, BridgeRights).
static const FName AcBridgeCountParameter(TEXT("User.BridgeCount"));
// Optional: 1 when User.BladeProfile is the crystal's (FBlade::bCrystalProfile), 0 when it is the metal's.
static const FName AcCrystalProfileParameter(TEXT("User.CrystalProfile"));
static TStaticArray<FName, AcWeaponElement::MaxBladeBridges> AcBridgeParameters(const TCHAR* Point)
{
	TStaticArray<FName, AcWeaponElement::MaxBladeBridges> Names;
	for (int32 Bridge = 0; Bridge < AcWeaponElement::MaxBladeBridges; ++Bridge)
	{
		Names[Bridge] = FName(*FString::Printf(TEXT("User.Bridge%s%d"), Point, Bridge));
	}
	return Names;
}
static const TStaticArray<FName, AcWeaponElement::MaxBladeBridges> AcBridgeStartParameters = AcBridgeParameters(TEXT("A"));
static const TStaticArray<FName, AcWeaponElement::MaxBladeBridges> AcBridgeEndParameters = AcBridgeParameters(TEXT("B"));
static const TStaticArray<FName, AcWeaponElement::MaxBladeBridges> AcBridgeLeftParameters = AcBridgeParameters(TEXT("L"));
static const TStaticArray<FName, AcWeaponElement::MaxBladeBridges> AcBridgeRightParameters = AcBridgeParameters(TEXT("R"));
static TStaticArray<FName, AcWeaponElement::BladeProfileStations> AcProfileParameters(const TCHAR* Profile)
{
	TStaticArray<FName, AcWeaponElement::BladeProfileStations> Names;
	for (int32 Station = 0; Station < AcWeaponElement::BladeProfileStations; ++Station)
	{
		Names[Station] = FName(*FString::Printf(TEXT("User.%s%d"), Profile, Station));
	}
	return Names;
}
static const TStaticArray<FName, AcWeaponElement::BladeProfileStations> AcBladeProfileParameters =
	AcProfileParameters(TEXT("BladeProfile"));
// Optional: the metal at each station itself (FBlade::CoreProfile), for a system that hangs things from an edge.
static const TStaticArray<FName, AcWeaponElement::BladeProfileStations> AcBladeCoreProfileParameters =
	AcProfileParameters(TEXT("BladeCoreProfile"));

// The parameters an overlay material reads.
static const FName AcOverlayIntensityParameter(TEXT("Intensity"));
static const FName AcOverlayStrengthParameter(TEXT("Strength"));
static const FName AcOverlayTintParameter(TEXT("Tint"));
static const FName AcOverlayBladeStartParameter(TEXT("BladeStart"));
static const FName AcOverlayBladeAxisParameter(TEXT("BladeAxis"));
static const FName AcOverlayBladeLengthParameter(TEXT("BladeLength"));
static const FName AcOverlayRoundnessParameter(TEXT("Roundness"));
static const FName AcOverlayHookCountParameter(TEXT("HookCount"));
static const TStaticArray<FName, AcWeaponElement::MaxBladeHooks> AcOverlayHookParameters = []
{
	TStaticArray<FName, AcWeaponElement::MaxBladeHooks> Names;
	for (int32 Hook = 0; Hook < AcWeaponElement::MaxBladeHooks; ++Hook)
	{
		Names[Hook] = FName(*FString::Printf(TEXT("Hook%d"), Hook));
	}
	return Names;
}();
static const FName AcOverlayBladeWidthAxisParameter(TEXT("BladeWidthAxis"));
static const TStaticArray<FName, AcWeaponElement::BladeProfileStations> AcOverlayProfileParameters = []
{
	TStaticArray<FName, AcWeaponElement::BladeProfileStations> Names;
	for (int32 Station = 0; Station < AcWeaponElement::BladeProfileStations; ++Station)
	{
		Names[Station] = FName(*FString::Printf(TEXT("Profile%d"), Station));
	}
	return Names;
}();
// An overlay's radius around a hook: the metal's own half-extent there, with room for a gem or crystal set on it.
static constexpr float AcHookRadiusScale = 1.3f;
static constexpr float AcMinHookRadiusCm = 2.5f;
static constexpr float AcMaxHookRadiusCm = 9.0f;

const TCHAR* AcWeaponElement::GetSystemPath(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry ? *Entry->SystemPath : nullptr;
}

const TCHAR* AcWeaponElement::GetOverlayPath(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry && !Entry->OverlayPath.IsEmpty() ? *Entry->OverlayPath : nullptr;
}

UNiagaraSystem* AcWeaponElement::LoadSystem(EAcWeaponElement Element)
{
	const TCHAR* Path = GetSystemPath(Element);
	return Path ? LoadObject<UNiagaraSystem>(nullptr, Path) : nullptr;
}

const TCHAR* AcWeaponElement::GetWorldSystemPath(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry && !Entry->WorldSystemPath.IsEmpty() ? *Entry->WorldSystemPath : nullptr;
}

UNiagaraSystem* AcWeaponElement::LoadWorldSystem(EAcWeaponElement Element)
{
	const TCHAR* Path = GetWorldSystemPath(Element);
	return Path ? LoadObject<UNiagaraSystem>(nullptr, Path) : nullptr;
}

UMaterialInterface* AcWeaponElement::LoadOverlay(EAcWeaponElement Element)
{
	const TCHAR* Path = GetOverlayPath(Element);
	return Path ? LoadObject<UMaterialInterface>(nullptr, Path) : nullptr;
}

bool AcWeaponElement::IsDrawnOnCrystal(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry && Entry->bDrawnOnCrystal;
}

bool AcWeaponElement::ReplacesWeaponLights(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry && Entry->bReplacesWeaponLights;
}

float AcWeaponElement::GetWeaponTranslucency(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry ? Entry->WeaponTranslucency : 0.0f;
}

AcWeaponElement::EBladeExtent AcWeaponElement::GetBladeExtent(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry ? Entry->Extent : EBladeExtent::Hooks;
}

float AcWeaponElement::GetRoundness(const FBlade& Blade)
{
	return FMath::Clamp(
		static_cast<float>((Blade.HalfThicknessCm / FMath::Max(Blade.HalfWidthCm, 0.01) - 0.25) / 0.6), 0.0f, 1.0f);
}

TArray<FVector4f> AcWeaponElement::GetOverlayHooks(const FBlade& Blade)
{
	TArray<FVector4f> Hooks;
	for (int32 Hook = 0; Hook < Blade.HookCount; ++Hook)
	{
		const FVector4f& Point = Blade.Hooks[Hook];
		if (Point.W > 0.0f)
		{
			Hooks.Add(Point);
			continue;
		}
		const double Along = Blade.LengthCm > 0.0 ? Point.X / Blade.LengthCm : 0.0;
		const int32 Station = FMath::Clamp(FMath::RoundToInt32(Along * (BladeProfileStations - 1)), 0,
			BladeProfileStations - 1);
		const FVector4f& Metal = Blade.Profile[Station];
		const float HalfExtent = FMath::Max(Metal.Z, Metal.W) > 0.0f ? FMath::Max(Metal.Z, Metal.W)
			: static_cast<float>(FMath::Max(Blade.HalfWidthCm, Blade.HalfThicknessCm));
		Hooks.Add(FVector4f(Point.X, Point.Y, Point.Z,
			FMath::Clamp(HalfExtent * AcHookRadiusScale, AcMinHookRadiusCm, AcMaxHookRadiusCm)));
	}
	return Hooks;
}

void AcWeaponElement::PlaceEffect(UNiagaraComponent& Component, const FBlade& Blade)
{
	const FMatrix Basis(Blade.Axis, Blade.WidthAxis, Blade.Axis ^ Blade.WidthAxis, FVector::ZeroVector);
	Component.SetRelativeLocationAndRotation(Blade.Start, Basis.ToQuat());
	Component.SetVariableFloat(AcBladeLengthParameter, static_cast<float>(Blade.LengthCm));
	// The hand is the actor's origin: behind the blade's start on a sword (its guard between), inside it on a bow.
	const double HandAlong = -(Blade.Start | Blade.Axis);
	Component.SetVariableFloat(AcHandAtParameter, Blade.LengthCm > 0.0
		? static_cast<float>(FMath::Clamp(HandAlong / Blade.LengthCm, -1.0, 1.0)) : 0.0f);
	Component.SetVariableFloat(AcBladeHalfWidthParameter, static_cast<float>(Blade.HalfWidthCm));
	Component.SetVariableFloat(AcBladeHalfThicknessParameter, static_cast<float>(Blade.HalfThicknessCm));
	for (int32 Station = 0; Station < BladeProfileStations; ++Station)
	{
		Component.SetVariableVec4(AcBladeProfileParameters[Station], FVector4(Blade.Profile[Station]));
		Component.SetVariableVec4(AcBladeCoreProfileParameters[Station], FVector4(Blade.CoreProfile[Station]));
	}
	Component.SetVariableInt(AcHookCountParameter, Blade.HookCount);
	for (int32 Hook = 0; Hook < MaxBladeHooks; ++Hook)
	{
		Component.SetVariableVec3(AcHookParameters[Hook], FVector(Blade.Hooks[Hook].X, Blade.Hooks[Hook].Y,
			Blade.Hooks[Hook].Z));
	}
	Component.SetVariableInt(AcBridgeCountParameter, Blade.BridgeCount);
	Component.SetVariableInt(AcCrystalProfileParameter, Blade.bCrystalProfile ? 1 : 0);
	for (int32 Bridge = 0; Bridge < MaxBladeBridges; ++Bridge)
	{
		Component.SetVariableVec3(AcBridgeStartParameters[Bridge], FVector(Blade.BridgeStarts[Bridge]));
		Component.SetVariableVec3(AcBridgeEndParameters[Bridge], FVector(Blade.BridgeEnds[Bridge]));
		Component.SetVariableVec3(AcBridgeLeftParameters[Bridge], FVector(Blade.BridgeLefts[Bridge]));
		Component.SetVariableVec3(AcBridgeRightParameters[Bridge], FVector(Blade.BridgeRights[Bridge]));
	}
}

void AcWeaponElement::SetIntensity(UNiagaraComponent& Component, float Intensity)
{
	Component.SetVariableFloat(AcIntensityParameter, Intensity);
}

void AcWeaponElement::SetStrength(UNiagaraComponent& Component, float Strength)
{
	Component.SetVariableFloat(AcStrengthParameter, Strength);
}

void AcWeaponElement::SetWind(UNiagaraComponent& Component, const FVector& WindCmPerSecond)
{
	Component.SetVariableVec3(AcWindParameter, WindCmPerSecond);
}

float AcWeaponElement::GetWindExposure(const FAcEnvironmentPresentationState& Environment)
{
	if (!Environment.bValid || !Environment.bWeatherValid)
	{
		return 0.0f;
	}
	if (Environment.bDungeonBreeze)
	{
		return 1.0f;
	}
	if (Environment.bIndoors || !FMath::IsFinite(Environment.ExteriorExposure) || !FMath::IsFinite(Environment.ShelterAmount))
	{
		return 0.0f;
	}
	return FMath::Min(FMath::Clamp(Environment.ExteriorExposure, 0.0f, 1.0f),
		1.0f - FMath::Clamp(Environment.ShelterAmount, 0.0f, 1.0f));
}

void AcWeaponElement::SetTint(UNiagaraComponent& Component, const FLinearColor& Tint)
{
	Component.SetVariableLinearColor(AcTintParameter, Tint);
}

void AcWeaponElement::SetOverlayTint(UMaterialInstanceDynamic& Overlay, const FLinearColor& Tint)
{
	Overlay.SetVectorParameterValue(AcOverlayTintParameter, Tint);
}

void AcWeaponElement::SetGround(UNiagaraComponent& Component, float GroundZ)
{
	Component.SetVariableFloat(AcGroundParameter, GroundZ);
}

void AcWeaponElement::SetGroundNormal(UNiagaraComponent& Component, const FVector& Normal)
{
	Component.SetVariableVec3(AcGroundNormalParameter, Normal);
}

void AcWeaponElement::SetFacing(UNiagaraComponent& Component, const FVector& Facing)
{
	Component.SetVariableVec3(AcFacingParameter, Facing);
}

void AcWeaponElement::SetArcTarget(UNiagaraComponent& Component, const FVector4f& Target)
{
	Component.SetVariableVec4(AcArcTargetParameter, FVector4(Target));
}

void AcWeaponElement::SetContact(UNiagaraComponent& Component, const FVector4f& Contact, const FVector& Normal)
{
	Component.SetVariableVec4(AcContactParameter, FVector4(Contact));
	Component.SetVariableVec3(AcContactNormalParameter, Normal);
}

void AcWeaponElement::SetRecentHits(UNiagaraComponent& Component, TConstArrayView<FVector4f> Hits)
{
	for (int32 Index = 0; Index < RecentHitCount; ++Index)
	{
		Component.SetVariableVec4(AcRecentHitParameters[Index],
			FVector4(Hits.IsValidIndex(Index) ? Hits[Index] : FVector4f(0.0f, 0.0f, 0.0f, 1.0e6f)));
	}
}

void AcWeaponElement::SetHit(UNiagaraComponent& Component, const FVector4f& Hit, const FVector& Bone, bool bCritical)
{
	Component.SetVariableVec4(AcHitParameter, FVector4(Hit));
	Component.SetVariableVec3(AcHitBoneParameter, Bone);
	Component.SetVariableFloat(AcHitCriticalParameter, bCritical ? 1.0f : 0.0f);
}

void AcWeaponElement::PlayHeroMoment(UNiagaraComponent& Component)
{
	if (const UWorld* World = Component.GetWorld())
	{
		// Engine.Time in the system is the world's time in seconds.
		Component.SetVariableFloat(AcHeroAtParameter, static_cast<float>(World->GetTimeSeconds()));
	}
}

bool AcWeaponElement::ReadsStrength(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AcStrengthParameter)) != nullptr;
}

bool AcWeaponElement::ReadsTint(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), AcTintParameter)) != nullptr;
}

bool AcWeaponElement::ReadsGround(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AcGroundParameter)) != nullptr;
}

bool AcWeaponElement::ReadsGroundNormal(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), AcGroundNormalParameter)) != nullptr;
}

bool AcWeaponElement::ReadsFacing(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), AcFacingParameter)) != nullptr;
}

bool AcWeaponElement::ReadsArcTarget(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec4Def(), AcArcTargetParameter)) != nullptr;
}

bool AcWeaponElement::ReadsContact(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec4Def(), AcContactParameter)) != nullptr;
}

bool AcWeaponElement::ReadsHit(const UNiagaraSystem& System)
{
	return System.GetExposedParameters().FindParameterOffset(
		FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec4Def(), AcHitParameter)) != nullptr;
}

TArray<FVector4f> AcWeaponElement::GetOverlayProfile(const FBlade& Blade)
{
	return TArray<FVector4f>(Blade.Profile.GetData(), BladeProfileStations);
}

void AcWeaponElement::DriveOverlay(UMaterialInstanceDynamic& Overlay, const UNiagaraComponent& Component, float Intensity,
	float Strength, float BladeLengthCm, float Roundness, TConstArrayView<FVector4f> Hooks,
	TConstArrayView<FVector4f> Profile)
{
	// The placed effect's frame is the blade's: it starts at the component and runs along its +X.
	Overlay.SetScalarParameterValue(AcOverlayIntensityParameter, Intensity);
	Overlay.SetScalarParameterValue(AcOverlayStrengthParameter, Strength);
	Overlay.SetVectorParameterValue(AcOverlayBladeStartParameter, FLinearColor(Component.GetComponentLocation()));
	Overlay.SetVectorParameterValue(AcOverlayBladeAxisParameter, FLinearColor(Component.GetForwardVector()));
	Overlay.SetScalarParameterValue(AcOverlayBladeLengthParameter, BladeLengthCm);
	Overlay.SetScalarParameterValue(AcOverlayRoundnessParameter, Roundness);
	// The metal at each station, in the effect frame (cm, unscaled), and the frame's flat (+Y) to read it across.
	Overlay.SetVectorParameterValue(AcOverlayBladeWidthAxisParameter, FLinearColor(Component.GetRightVector()));
	for (int32 Station = 0; Station < FMath::Min(Profile.Num(), BladeProfileStations); ++Station)
	{
		const FVector4f& Metal = Profile[Station];
		Overlay.SetVectorParameterValue(AcOverlayProfileParameters[Station], FLinearColor(Metal.X, Metal.Y, Metal.Z, Metal.W));
	}
	// Each hook in world space (RGB, cm) with its radius (A), scaled with the weapon.
	const FTransform& Frame = Component.GetComponentTransform();
	const int32 Count = FMath::Min(Hooks.Num(), MaxBladeHooks);
	Overlay.SetScalarParameterValue(AcOverlayHookCountParameter, static_cast<float>(Count));
	for (int32 Hook = 0; Hook < Count; ++Hook)
	{
		const FVector World = Frame.TransformPosition(FVector(Hooks[Hook].X, Hooks[Hook].Y, Hooks[Hook].Z));
		Overlay.SetVectorParameterValue(AcOverlayHookParameters[Hook], FLinearColor(static_cast<float>(World.X),
			static_cast<float>(World.Y), static_cast<float>(World.Z),
			Hooks[Hook].W * static_cast<float>(Frame.GetMaximumAxisScale())));
	}
}
