#include "AcWorldPortalComponent.h"
#include "AcRemasterSourceMaterials.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcLightingController.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcSetupLightService.h"
#include "AcWorldPick.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Util/AcMeshCollision.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MattekarRenditionSubsystem.h"
#include "Misc/ScopeExit.h"

static const FSoftObjectPath WorldPortalMaterialPath(
	TEXT("/Game/Mattekar/RuntimeContent/Effects/WorldPortal/M_AcWorldPortal.M_AcWorldPortal"));
static const FSoftObjectPath WorldPortalHiddenPath(
	TEXT("/Game/Mattekar/RuntimeContent/Effects/WorldPortal/M_AcWorldPortalHidden.M_AcWorldPortalHidden"));
// The effect's bound: a 100 cm sphere the shader treats as local radius 50.
static const FSoftObjectPath WorldPortalBoundPath(TEXT("/Engine/BasicShapes/Sphere.Sphere"));

// The portal's heart cycle, like the life stone's: energy gathers, then releases in a
// wave. portal.hlsl derives the same Gather and Release from the phase set below.
static constexpr double HeartSeconds = 7.0;

#if WITH_EDITOR
static TAutoConsoleVariable<float> CVarPortalCapturePhase(TEXT("ac.Portal.CapturePhase"), -1.0f,
	TEXT("Hold the Remastered world portal pulse in PIE for captures (-1 = live, otherwise 0..1)."));
#endif

static float HeartGather(float Phase)
{
	return FMath::SmoothStep(0.f, .55f, Phase) * (1.f - FMath::SmoothStep(.55f, .62f, Phase));
}

static float HeartRelease(float Phase)
{
	return FMath::SmoothStep(.58f, .62f, Phase) * (1.f - FMath::SmoothStep(.62f, .95f, Phase));
}

// Marks the native light UpdateLighting reads, so the setup-light service asks only that one.
static const FName NativeLightTag(TEXT("AcWorldPortalNativeLight"));

// The native light is all a portal hall has, so auto-exposure re-meters its slow changes within
// about half a second, and the display curve shrinks what is left: a 0.85-1.25 swing measured
// about 4 percent on screen (#3654). 1 is a 0.6 rest, back to native as energy gathers and a
// 1.7 peak on the fast release, which outruns the eye's adaptation.
static TAutoConsoleVariable<float> CVarPortalLightSwell(TEXT("ac.PortalLightSwell"), 1.0f,
	TEXT("Strength of a Remastered world portal's swell on its native room light (1 default;\n")
	TEXT("0 = steady at the native level, and restores it live; up to 2)."));

float UAcWorldPortalComponent::GetNativeLightScale(const ULightComponent& Light)
{
	if (!Light.ComponentHasTag(NativeLightTag)) { return 1.f; }
	const AActor* Owner = Light.GetOwner();
	const UAcWorldPortalComponent* Portal = Owner ? Owner->FindComponentByClass<UAcWorldPortalComponent>() : nullptr;
	if (!Portal || !Portal->IsPresenting()) { return 1.f; }
	// The light that fills the room beats with the heart: it rests dim, climbs back as energy
	// gathers and swells on release, keeping the native hue.
	const float Swell = FMath::Clamp(CVarPortalLightSwell.GetValueOnGameThread(), 0.f, 2.f);
	const float Shape = -.4f + .4f * HeartGather(Portal->HeartPhase) + 1.1f * HeartRelease(Portal->HeartPhase);
	return FMath::Max(0.f, 1.f + Swell * Shape);
}

bool UAcWorldPortalComponent::IsPortalLight(const ULightComponent& Light)
{
	const AActor* Owner = Light.GetOwner();
	return Owner && Owner->FindComponentByClass<UAcWorldPortalComponent>();
}

UAcWorldPortalComponent::UAcWorldPortalComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UAcWorldPortalComponent::Supports(const UWorld& World, uint32 SetupId)
{
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcRuntimeSkeletalCacheDomain* Cache = Bridge ? Bridge->GetDomain<UAcRuntimeSkeletalCacheDomain>() : nullptr;
	const FAcRuntimeSkeletalCompose* Compose = Cache ? Cache->FindSetupCompose(SetupId) : nullptr;
	// All color variants of the native portal share this one-part surface. Match the
	// source identity instead of maintaining a list of every colored Setup alias.
	return Compose && Compose->PartGfx.Num() == 1 && Compose->PartGfx[0] == 0x0100168Bu;
}

void UAcWorldPortalComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
	const bool bSupported = Supports(*Actor.GetWorld(), SetupId);
	UAcWorldPortalComponent* Existing = Actor.FindComponentByClass<UAcWorldPortalComponent>();
	if (!bSupported)
	{
		if (Existing) { Existing->DestroyComponent(); }
		return;
	}
	if (Existing) { return; }
	USkeletalMeshComponent* Source = Actor.FindComponentByClass<USkeletalMeshComponent>();
	if (!Source) { return; }
	UAcWorldPortalComponent* Component = NewObject<UAcWorldPortalComponent>(&Actor);
	Component->Source = Source;
	Actor.AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(Source);
}

bool UAcWorldPortalComponent::ApplyMaterial()
{
	if (!PortalMaterial || !HiddenMaterial || !NativeAppearance) { return false; }
	SourceMaterials.SetNum(Source->GetNumMaterials());
	bool bReady = !SourceMaterials.IsEmpty();
	AcRemasterSourceMaterials::Visit(*Source, [this, &bReady](int32 Slot)
	{
		UMaterialInterface* Bound = Source->GetMaterial(Slot);
		if (!AcRemasterSourceMaterials::MatchesInstalledMaterial(Bound, HiddenMaterial))
		{
			UMaterialInterface* Stable = UAcEffectsDomain::ResolveStableMaterial(this, Bound);
			// Leave an active dissolve wrapper in control of the surface.
			if (!Stable || Stable != Bound || AcRemasterSourceMaterials::MatchesInstalledMaterial(Stable, HiddenMaterial))
			{
				bReady = false;
				return;
			}
			SourceMaterials[Slot] = Stable;
		}
		bReady &= SourceMaterials[Slot] != nullptr;
	});
	if (!bReady) { return false; }
	UTexture* NativeColor = nullptr;
	if (!NativeAppearance->GetTextureParameterValue(TEXT("BaseColor"), NativeColor) || !NativeColor)
	{
		Restore();
		return false;
	}
	// The shader samples only the source hue. Geometry, filaments and clouds are
	// procedural; runtime texture swaps and palette recolors keep their native color.
	PortalMaterial->SetTextureParameterValue(TEXT("NativeColor"), NativeColor);
	PortalMaterial->SetScalarParameterValue(TEXT("GlowGain"), UAcLightingController::GetGlowGain());
	AcRemasterSourceMaterials::Visit(*Source, [this](int32 Slot)
	{
		Source->SetMaterial(Slot, HiddenMaterial);
	});
	return true;
}

void UAcWorldPortalComponent::SetNativeAppearance(UMaterialInterface* Material)
{
	NativeAppearance = Material;
	if (!NativeAppearance) { Restore(); }
}

bool UAcWorldPortalComponent::IsPresenting() const
{
	bool bPresenting = Surface && Surface->IsVisible() && IsValid(Source) && Source->GetNumMaterials() > 0;
	if (bPresenting)
	{
		AcRemasterSourceMaterials::Visit(*Source, [this, &bPresenting](int32 Slot)
		{
			bPresenting &= AcRemasterSourceMaterials::MatchesInstalledMaterial(Source->GetMaterial(Slot), HiddenMaterial);
		});
	}
	return bPresenting;
}

bool UAcWorldPortalComponent::PrepareSurface()
{
	UMaterialInterface* Master = Cast<UMaterialInterface>(WorldPortalMaterialPath.ResolveObject());
	HiddenMaterial = Cast<UMaterialInterface>(WorldPortalHiddenPath.ResolveObject());
	UStaticMesh* Bound = Cast<UStaticMesh>(WorldPortalBoundPath.ResolveObject());
	if (!Master || !HiddenMaterial || !Bound) { return false; }
	PortalMaterial = UMaterialInstanceDynamic::Create(Master, this);
	Surface = NewObject<UStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(Surface);
	Surface->SetupAttachment(Source);
	Surface->SetMobility(EComponentMobility::Movable);
	Surface->SetStaticMesh(Bound);
	Surface->SetMaterial(0, PortalMaterial);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AcUtil::OptOutOfCameraCollision(*Surface);
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetCastShadow(false);
	Surface->SetAffectDistanceFieldLighting(false);
	Surface->SetVisibility(false);
	// The bound sphere spans several metres around the swirl it draws: the portal picks by its native swirl
	// (the hidden source rig), never by this bound (#3517).
	Surface->ComponentTags.Add(AcWorldPick::NoPickTag);
	Surface->RegisterComponent();
	return true;
}

void UAcWorldPortalComponent::Restore()
{
	if (IsValid(Source))
	{
		AcRemasterSourceMaterials::Visit(*Source, [this](int32 Slot)
		{
			if (SourceMaterials.IsValidIndex(Slot)
				&& AcRemasterSourceMaterials::MatchesInstalledMaterial(Source->GetMaterial(Slot), HiddenMaterial)
				&& SourceMaterials[Slot])
			{
				Source->SetMaterial(Slot, SourceMaterials[Slot]);
			}
		});
	}
	if (Surface) { Surface->SetVisibility(false); }
	if (Glow) { Glow->SetVisibility(false); }
	if (GroundGlow) { GroundGlow->SetVisibility(false); }
}

void UAcWorldPortalComponent::UpdateLighting(float Phase, float DistanceCm)
{
	HeartPhase = Phase;
	UPointLightComponent* Native = nullptr;
	TInlineComponentArray<UPointLightComponent*> Lights(GetOwner());
	for (UPointLightComponent* Light : Lights)
	{
		if (Light != Glow && Light != GroundGlow) { Native = Light; break; }
	}
	if (Native && !Native->ComponentHasTag(NativeLightTag)) { Native->ComponentTags.Add(NativeLightTag); }
	const float Fade = 1.f - FMath::SmoothStep(2000.f, 2500.f, DistanceCm);
	if (!Native || !Native->IsVisible() || Fade <= 0.f)
	{
		if (Glow) { Glow->SetVisibility(false); }
		if (GroundGlow) { GroundGlow->SetVisibility(false); }
		return;
	}
	if (!Glow)
	{
		Glow = NewObject<UPointLightComponent>(GetOwner(), TEXT("WorldPortalGlow"));
		GroundGlow = NewObject<USpotLightComponent>(GetOwner(), TEXT("WorldPortalGroundGlow"));
		for (UPointLightComponent* Light : {Glow.Get(), static_cast<UPointLightComponent*>(GroundGlow.Get())})
		{
			GetOwner()->AddInstanceComponent(Light);
			Light->SetupAttachment(Source);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetSpecularScale(0.f);
			// Interior partitions must occlude both the local glow and downward wash.
			Light->SetCastShadows(true);
			Light->bAffectTranslucentLighting = false;
			Light->RegisterComponent();
		}
		Glow->SetAttenuationRadius(480.f);
		Glow->SetSourceRadius(40.f);
		GroundGlow->SetAttenuationRadius(700.f);
		GroundGlow->SetSourceRadius(60.f);
		GroundGlow->SetInnerConeAngle(70.f);
		GroundGlow->SetOuterConeAngle(86.f);
	}
	Glow->SetForceCachedShadowsForMovablePrimitives(UAcSetupLightService::HoldsPortalTreeShadows());
	GroundGlow->SetForceCachedShadowsForMovablePrimitives(UAcSetupLightService::HoldsPortalTreeShadows());
	// Like the life stone, a soft nearby glow and a broad downward wash keep the
	// energy grounded between pulses. The portal retains its native hue and seven-
	// second heart cycle; the source light keeps its native color and range and swells
	// on the same cycle through GetNativeLightScale, at any distance.
	const float Lumens = 24000.f + 10000.f * HeartGather(Phase) + 64000.f * HeartRelease(Phase);
	// Deepen the source saturation like the life stone's blue spill. Preserve the
	// strongest channel and neutral colors instead of imposing blue on every portal.
	const FLinearColor NativeColor = Native->GetLightColor();
	const float Peak = FMath::Max(FMath::Max3(NativeColor.R, NativeColor.G, NativeColor.B), .00001f);
	const FLinearColor SpillColor(NativeColor.R * NativeColor.R / Peak,
		NativeColor.G * NativeColor.G / Peak, NativeColor.B * NativeColor.B / Peak);
	const FVector Center = Surface->GetComponentLocation();
	Glow->SetWorldLocation(Center - FVector(0, 0, 30));
	GroundGlow->SetWorldLocationAndRotation(Center - FVector(0, 0, 60), FRotator(-90, 0, 0));
	Glow->SetLightColor(SpillColor);
	GroundGlow->SetLightColor(SpillColor);
	Glow->SetIntensity(Lumens * .045f * Fade);
	GroundGlow->SetIntensity(Lumens * .25f * Fade);
	Glow->SetVisibility(true);
	GroundGlow->SetVisibility(true);
}

void UAcWorldPortalComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source)) { DestroyComponent(); return; }
	// The native swirl rows give way to the surface (or come back) on the next tick, not the next client frame (#4327).
	const bool bWasPresenting = IsPresenting();
	ON_SCOPE_EXIT
	{
		if (IsPresenting() != bWasPresenting) { UAcEffectsDomain::InvalidateNativePresentationFor(*this); }
	};
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	bool bRemastered = false;
	if (Rendition)
	{
		for (const FMattekarRenditionFamilyStatus& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::Effects)
			{
				bRemastered = Family.Requested == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}
	if (!bRemastered || Source->GetNumMaterials() == 0 || GetOwner()->IsHidden() ||
		!Source->IsVisible() || Source->bHiddenInGame)
	{
		Restore();
		return;
	}
	if (!PresentationLoad.IsRequested())
	{
		PresentationLoad.Request({WorldPortalMaterialPath, WorldPortalHiddenPath, WorldPortalBoundPath});
	}
	if (!Surface && PresentationLoad.IsComplete()) { PrepareSurface(); }
	if (!Surface || !ApplyMaterial()) { Restore(); return; }
	// World-fixed and yawed with the native object, whose heading (local -Y here, under the
	// AC->UE mirror) is the normal of the plane the retail swirl quads are anchored on.
	Surface->SetWorldLocationAndRotation(Source->GetSocketLocation(TEXT("Part00")),
		FRotator(0.0, Source->GetComponentRotation().Yaw, 0.0));
	// Reduce the remastered bound to 80 percent of the original three-quad span
	// for tighter areas. Only the visual surface shrinks; the native object stays put.
	Surface->SetWorldScale3D(Source->GetComponentScale() * (2.823f * 3.0f * .8f));
	Surface->SetVisibility(true);
	// The native object's origin rests on the ground: the shader dissolves the disc's
	// base into it from any view angle (bound units, local radius 50 cm before scale).
	const FVector Center = Surface->GetComponentLocation();
	PortalMaterial->SetScalarParameterValue(TEXT("GroundLevel"),
		static_cast<float>((Source->GetComponentLocation().Z - Center.Z) / (50.0 * Surface->GetComponentScale().Z)));
	float Phase = static_cast<float>(FMath::Fmod(GetWorld()->GetTimeSeconds() / HeartSeconds, 1.0));
#if WITH_EDITOR
	const float CapturePhase = CVarPortalCapturePhase.GetValueOnGameThread();
	if (GetWorld()->WorldType == EWorldType::PIE && CapturePhase >= 0.0f)
	{
		Phase = FMath::Min(CapturePhase, 1.0f);
	}
#endif
	PortalMaterial->SetScalarParameterValue(TEXT("HeartPhase"), Phase);
	const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	const float Distance = Camera ? static_cast<float>(FVector::Distance(Camera->GetCameraLocation(), Center)) : FLT_MAX;
	UpdateLighting(Phase, Distance);
}

void UAcWorldPortalComponent::PostInitProperties()
{
	Super::PostInitProperties();
	UAcSetupLightService::NoteOwnerPartsChanged();
}

void UAcWorldPortalComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	UAcSetupLightService::NoteOwnerPartsChanged();
	// Unconditionally: a portal destroyed because its source went away no longer reads as presenting, though the
	// native rows may still be held back from its last walk.
	UAcEffectsDomain::InvalidateNativePresentationFor(*this);
	Restore();
	if (IsValid(Surface)) { Surface->DestroyComponent(); }
	if (IsValid(Glow)) { Glow->DestroyComponent(); }
	if (IsValid(GroundGlow)) { GroundGlow->DestroyComponent(); }
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
