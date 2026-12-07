#include "AcStaticWeaponElementComponent.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcItemReplacement.h"
#include "AcItemReplacementComponent.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "AcWeaponElementDomain.h"
#include "AcWeaponElementPlacement.h"
#include "AcWeaponElementTable.h"
#include "CollisionQueryParams.h"
#include "Components/MeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

// How far below the blade the ground is looked for, and where it is taken to be when none is found (the game's).
static constexpr double AcStaticElementGroundTraceCm = 500.0;
static constexpr double AcStaticElementGroundFallbackCm = 110.0;

UAcStaticWeaponElementComponent::UAcStaticWeaponElementComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.25f;
}

void UAcStaticWeaponElementComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	const UAcAssetLibrary* Assets = Program.Assets.Get();
	const TArray<FAcEmitterSpec>* Specs = Assets ? Assets->FindSetupParticleSpecs(SetupId) : nullptr;
	AActor* Actor = Program.GetOwner();
	if (!Specs || !Actor)
	{
		return;
	}
	TArray<uint32> SetupEmitters;
	for (const FAcEmitterSpec& Spec : *Specs)
	{
		SetupEmitters.AddUnique(Spec.EmitterInfoId);
	}
	EAcWeaponElement Element = EAcWeaponElement::None;
	float Strength = 0.f;
	FLinearColor Tint = FLinearColor::Transparent;
	TArray<FVector> Hooks;
	TArray<uint32> Claimed;
	for (const FAcEmitterSpec& Spec : *Specs)
	{
		const FAcWeaponElementClaim Claim =
			FAcWeaponElementTable::Shipped().Classify(Spec.EmitterInfoId, SetupId, SetupEmitters);
		// One element per weapon, the first claimed: a Setup's emitters belong to one effect.
		if (Claim.Element == EAcWeaponElement::None || (Element != EAcWeaponElement::None && Claim.Element != Element))
		{
			continue;
		}
		Element = Claim.Element;
		// The root-baked hook, AC metres to UE centimetres as the object mirror converts (x, -y, z).
		Hooks.Add(FVector(Spec.AcOffset.X, -Spec.AcOffset.Y, Spec.AcOffset.Z) * 100.0);
		Claimed.AddUnique(Spec.EmitterInfoId);
		Strength = FMath::Max(Strength, Claim.Strength);
		if (Tint.A <= 0.f)
		{
			Tint = Claim.Tint;
		}
	}
	if (Element == EAcWeaponElement::None)
	{
		return;
	}
	if (UAcStaticWeaponElementComponent* Existing = Actor->FindComponentByClass<UAcStaticWeaponElementComponent>())
	{
		if (Existing->Source == &Program)
		{
			return;
		}
		Existing->DestroyComponent();
	}
	UAcStaticWeaponElementComponent* Component = NewObject<UAcStaticWeaponElementComponent>(Actor);
	Component->Source = &Program;
	Component->Element = Element;
	Component->Strength = Strength;
	Component->Tint = Tint;
	Component->HooksCm = MoveTemp(Hooks);
	Component->ClaimedEmitters = MoveTemp(Claimed);
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

static UNiagaraComponent* AcSpawnStaticEffect(USceneComponent& Frame, UNiagaraSystem& System)
{
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(Frame.GetOwner());
	Component->SetupAttachment(&Frame);
	Component->SetAutoActivate(false);
	Component->SetAutoDestroy(false);
	Component->RegisterComponent();
	Component->SetAsset(&System);
	return Component;
}

bool UAcStaticWeaponElementComponent::LoadPresentation()
{
	UNiagaraSystem* System = AcWeaponElement::LoadSystem(Element);
	// A weapon drawn weaker, or in its set's colour, needs a system that reads it, as the game's (ReplacesEmitter).
	if (!System || (Strength < 1.f && !AcWeaponElement::ReadsStrength(*System)) ||
		(Tint.A > 0.f && !AcWeaponElement::ReadsTint(*System)))
	{
		return false;
	}
	Effect = AcSpawnStaticEffect(*Source, *System);
	if (UNiagaraSystem* World = AcWeaponElement::LoadWorldSystem(Element))
	{
		WorldEffect = AcSpawnStaticEffect(*Source, *World);
	}
	if (UMaterialInterface* Material = AcWeaponElement::LoadOverlay(Element))
	{
		Overlay = UMaterialInstanceDynamic::Create(Material, this);
		AcWeaponElement::SetOverlayTint(*Overlay, Tint);
	}
	return true;
}

bool UAcStaticWeaponElementComponent::Place()
{
	// The mesh drawn here, in the Setup's frame: the item's Remastered payload while it shows (its coarsest LOD; it
	// keeps the retail length and grip, ADR 0045), else the Classic mesh.
	FString Payload = UAcItemReplacementComponent::FindDrawnPayload(*GetOwner());
	bool bPending = false;
	if (!Payload.IsEmpty() && !AcItemReplacement::RequestPayload(Payload, bPending))
	{
		if (bPending)
		{
			return false;
		}
		Payload.Reset();
	}
	const TArray<FAcRuntimeStaticMeshData>* Lods = Payload.IsEmpty() ? nullptr : AcItemReplacement::FindPayloadLods(Payload);
	const uint32 SetupId = Source->GetSetupId();
	const FAcRuntimeStaticMeshData* Mesh =
		Lods && !Lods->IsEmpty() ? &Lods->Last() : AcItemReplacement::FindClassicMesh(SetupId);
	TArray<FVector3f> VerticesCm;
	if (Mesh)
	{
		VerticesCm.Reserve(Mesh->Vertices.Num());
		for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh->Vertices)
		{
			VerticesCm.Add(Vertex.Position);
		}
	}
	const TArray<FVector3f> CrystalCm = Mesh && AcWeaponElement::IsDrawnOnCrystal(Element)
		? AcItemReplacement::FindCrystalPoints(*Mesh, VerticesCm, Lods ? Payload : FString()) : TArray<FVector3f>();
	AcWeaponElement::FBlade Blade;
	if (!AcWeaponElement::SolveBlade(HooksCm, CrystalCm.IsEmpty() ? TConstArrayView<FVector3f>(VerticesCm) : CrystalCm,
			AcWeaponElement::GetBladeExtent(Element), Blade,
			CrystalCm.IsEmpty() && Mesh ? TConstArrayView<uint32>(Mesh->Indices) : TConstArrayView<uint32>()))
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_WEAPON_ELEMENT static 0x%08X %s: the blade did not solve (%d hooks, %d vertices)"),
			SetupId, AcWeaponElement::GetName(Element), HooksCm.Num(), VerticesCm.Num());
		return false;
	}
	UE_LOG(LogAcObjectMirror, Verbose, TEXT("AC_WEAPON_ELEMENT static 0x%08X %s: %d hooks, %d vertices, blade %.1f cm"),
		SetupId, AcWeaponElement::GetName(Element), HooksCm.Num(), VerticesCm.Num(), Blade.LengthCm);
	if (Mesh)
	{
		AcWeaponElement::FollowCrystal(CrystalCm, Blade);
		AcWeaponElement::FindBridges(VerticesCm, Mesh->Indices, Blade);
	}
	PlacedPayload = MoveTemp(Payload);
	BladeLengthCm = static_cast<float>(Blade.LengthCm);
	Roundness = AcWeaponElement::GetRoundness(Blade);
	OverlayHooks = AcWeaponElement::GetOverlayHooks(Blade);
	OverlayProfile = AcWeaponElement::GetOverlayProfile(Blade);
	// A weapon lying alone faces along its actor's -Y, as the game's (AcWielderFacing), level.
	const FVector Facing = (GetOwner()->GetActorQuat().GetAxisY() * -1.).GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector);
	for (UNiagaraComponent* Each : {Effect.Get(), WorldEffect.Get()})
	{
		if (!Each)
		{
			continue;
		}
		AcWeaponElement::PlaceEffect(*Each, Blade);
		AcWeaponElement::SetIntensity(*Each, 1.f);
		AcWeaponElement::SetStrength(*Each, Strength);
		AcWeaponElement::SetTint(*Each, Tint);
		// It lies still in a dungeon or on a rack: no air moves it, nothing wields or swings it.
		AcWeaponElement::SetWind(*Each, FVector::ZeroVector);
		AcWeaponElement::SetFacing(*Each, Facing);
		AcWeaponElement::SetArcTarget(*Each, FVector4f(0.f, 0.f, 0.f, 0.f));
		AcWeaponElement::SetContact(*Each, FVector4f(0.f, 0.f, 0.f, 0.f), FVector::UpVector);
	}
	// Where falling layers settle: the floor under the blade's start.
	const FVector Start = Effect->GetComponentLocation();
	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcStaticWeaponElementGround), false, GetOwner());
	const bool bGround = GetWorld() && GetWorld()->LineTraceSingleByChannel(Hit, Start,
		Start - FVector(0., 0., AcStaticElementGroundTraceCm), ECC_Visibility, Params);
	const float GroundZ = static_cast<float>(bGround ? Hit.ImpactPoint.Z : Start.Z - AcStaticElementGroundFallbackCm);
	for (UNiagaraComponent* Each : {Effect.Get(), WorldEffect.Get()})
	{
		if (Each)
		{
			AcWeaponElement::SetGround(*Each, GroundZ);
			AcWeaponElement::SetGroundNormal(*Each, bGround ? Hit.ImpactNormal : FVector::UpVector);
		}
	}
	if (Overlay)
	{
		AcWeaponElement::DriveOverlay(*Overlay, *Effect, 1.f, Strength, BladeLengthCm, Roundness, OverlayHooks,
			OverlayProfile);
	}
	return true;
}

void UAcStaticWeaponElementComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2 &&
		UAcWeaponElementDomain::IsEnabledByConsole();
	if (bEffects && !PresentationLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths;
		for (const TCHAR* Path : {AcWeaponElement::GetSystemPath(Element), AcWeaponElement::GetWorldSystemPath(Element),
				AcWeaponElement::GetOverlayPath(Element)})
		{
			if (Path)
			{
				Paths.Emplace(Path);
			}
		}
		PresentationLoad.Request(Paths);
	}
	if (bEffects && !bLoadAttempted && PresentationLoad.IsComplete())
	{
		bLoadAttempted = true;
		bReady = LoadPresentation();
	}
	// The item's payload can arrive (or go) after the effect was placed: the blade hugs what is drawn.
	if (bEffects && bReady && (!bPlaced || UAcItemReplacementComponent::FindDrawnPayload(*GetOwner()) != PlacedPayload))
	{
		bPlaced = Place();
	}
	SetPresenting(bEffects && bPlaced && !GetOwner()->IsHidden() && Source->IsCellEligible() &&
		!UAcItemReplacementComponent::IsHiddenForLoad(*GetOwner()));
}

void UAcStaticWeaponElementComponent::SetPresenting(bool bInPresenting)
{
	if (bInPresenting)
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (IsValid(Pair.Value.Component) && ClaimedEmitters.Contains(Pair.Value.InfoId))
			{
				Pair.Value.Component->SetPresentationReplaced(true);
			}
		}
		// Every frame it presents, so a mesh drawn after placement (the item's Remastered model) carries it too; a
		// mesh with another overlay keeps that one.
		const TInlineComponentArray<UMeshComponent*> Meshes(GetOwner());
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Overlay && !Mesh->GetOverlayMaterial())
			{
				Mesh->SetOverlayMaterial(Overlay);
			}
		}
	}
	if (bInPresenting == bPresenting)
	{
		return;
	}
	bPresenting = bInPresenting;
	for (UNiagaraComponent* Each : {Effect.Get(), WorldEffect.Get()})
	{
		if (!Each)
		{
			continue;
		}
		if (bPresenting)
		{
			Each->Activate(true);
		}
		else
		{
			Each->Deactivate();
		}
	}
	if (!bPresenting)
	{
		HandBackEmitters();
	}
}

void UAcStaticWeaponElementComponent::HandBackEmitters()
{
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (IsValid(Pair.Value.Component) && ClaimedEmitters.Contains(Pair.Value.InfoId))
			{
				Pair.Value.Component->SetPresentationReplaced(false);
			}
		}
	}
	if (Overlay && GetOwner())
	{
		const TInlineComponentArray<UMeshComponent*> Meshes(GetOwner());
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh->GetOverlayMaterial() == Overlay)
			{
				Mesh->SetOverlayMaterial(nullptr);
			}
		}
	}
}

void UAcStaticWeaponElementComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	HandBackEmitters();
	for (UNiagaraComponent* Each : {Effect.Get(), WorldEffect.Get()})
	{
		if (IsValid(Each))
		{
			Each->DestroyComponent();
		}
	}
	Effect = nullptr;
	WorldEffect = nullptr;
	Overlay = nullptr;
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
