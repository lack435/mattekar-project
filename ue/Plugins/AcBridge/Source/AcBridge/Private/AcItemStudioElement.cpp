#include "AcItemStudioElement.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcItemReplacement.h"
#include "AcItemStudioCapture.h"
#include "AcParticles.h"
#include "AcWeaponElementPlacement.h"
#include "AcWeaponElementRegistry.h"
#include "AcWeaponElementTable.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

// The studio's simulation step: steady, and fine enough that a fast swing's wake stays continuous.
static constexpr double AcStudioElementStepSeconds = 1.0 / 120.0;

EAcWeaponElement AcStudioWeaponElement(const FString& Element)
{
	return FAcWeaponElementRegistry::Shipped().Find(Element);
}

/** Element's hooks on SetupId (its DefaultScript emitters the game draws as that element), in its own frame in
 *  centimetres, and the strength and colour the game gives them. */
static TArray<FVector> AcStudioElementHooks(const UAcAssetLibrary& Assets, uint32 SetupId, EAcWeaponElement Element,
	float& OutStrength, FLinearColor& OutTint)
{
	TArray<FVector> Hooks;
	const TArray<FAcEmitterSpec>* Specs = Assets.FindSetupParticleSpecs(SetupId);
	if (!Specs)
	{
		return Hooks;
	}
	TArray<uint32> SetupEmitters;
	for (const FAcEmitterSpec& Spec : *Specs)
	{
		SetupEmitters.AddUnique(Spec.EmitterInfoId);
	}
	OutStrength = 0.0f;
	for (const FAcEmitterSpec& Spec : *Specs)
	{
		const FAcWeaponElementClaim Claim =
			FAcWeaponElementTable::Shipped().Classify(Spec.EmitterInfoId, SetupId, SetupEmitters);
		if (Claim.Element == Element)
		{
			// The root-baked hook, AC metres to UE centimetres as the object mirror converts (x, -y, z).
			Hooks.Add(FVector(Spec.AcOffset.X, -Spec.AcOffset.Y, Spec.AcOffset.Z) * 100.0);
			OutStrength = FMath::Max(OutStrength, Claim.Strength);
			if (OutTint.A <= 0.0f)
			{
				OutTint = Claim.Tint;
			}
		}
	}
	return Hooks;
}

bool AcSolveStudioBlade(UWorld& World, uint32 SetupId, const FString& PayloadDirectory, const FString& Element,
	AcWeaponElement::FBlade& OutBlade, float& OutStrength, FLinearColor& OutTint, FString& OutNote, FString& OutError)
{
	OutStrength = 1.0f;
	OutTint = FLinearColor::Transparent;
	const EAcWeaponElement GameElement = AcStudioWeaponElement(Element);
	// The Classic mesh the game solves on; a payload keeps the retail length and grip (ADR 0045), so its own mesh
	// stands in when the player's content is not mounted.
	const FAcRuntimeStaticMeshData* Mesh = AcItemReplacement::FindClassicMesh(SetupId);
	if (!Mesh && !PayloadDirectory.IsEmpty())
	{
		Mesh = AcItemReplacement::FindPayloadMesh(PayloadDirectory, 0);
	}
	TArray<FVector3f> VerticesCm;
	if (Mesh)
	{
		VerticesCm.Reserve(Mesh->Vertices.Num());
		for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh->Vertices)
		{
			VerticesCm.Add(Vertex.Position);
		}
	}
	// The item's own Setup first, then the aliases sharing its payload (an elemental weapon is its own Setup).
	TArray<uint32> Setups{SetupId};
	for (const uint32 Alias : AcItemReplacement::FindRegisteredSetups(PayloadDirectory))
	{
		Setups.AddUnique(Alias);
	}
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
	TArray<FVector> Hooks;
	uint32 HookSetup = 0;
	for (int32 Index = 0; Assets && Index < Setups.Num() && Hooks.IsEmpty(); ++Index)
	{
		Hooks = AcStudioElementHooks(*Assets, Setups[Index], GameElement, OutStrength, OutTint);
		HookSetup = Setups[Index];
	}
	AcWeaponElement::EBladeExtent Extent = AcWeaponElement::GetBladeExtent(GameElement);
	if (Hooks.IsEmpty())
	{
		OutStrength = 1.0f;
		// No retail Setup to copy: one hook at the far end, and the effect beyond the hand, as lightning's single
		// point reads.
		FVector Far{FVector::ZeroVector};
		for (const FVector3f& Vertex : VerticesCm)
		{
			if (FVector(Vertex).SizeSquared() > Far.SizeSquared())
			{
				Far = FVector(Vertex);
			}
		}
		if (Far.IsNearlyZero())
		{
			OutError = TEXT("the element needs the item's mesh to place on, and neither the Classic mesh nor a payload "
				"mesh loaded");
			return false;
		}
		Hooks.Add(Far);
		Extent = AcWeaponElement::EBladeExtent::WholeWeapon;
		OutNote = FString::Printf(TEXT("no Setup registered to this item carries %s (or the particle manifests are not "
			"loaded): the effect spans the whole weapon beyond the hand"), AcWeaponElement::GetName(GameElement));
	}
	else if (HookSetup != SetupId)
	{
		OutNote = FString::Printf(TEXT("%s hooks from 0x%08X"), AcWeaponElement::GetName(GameElement), HookSetup);
	}
	// A look drawn on the crystal alone lies along the crystal (the game's UAcWeaponElementDomain::Resolve).
	const bool bClassic = Mesh && Mesh == AcItemReplacement::FindClassicMesh(SetupId);
	const TArray<FVector3f> CrystalCm = Mesh && AcWeaponElement::IsDrawnOnCrystal(GameElement)
		? AcItemReplacement::FindCrystalPoints(*Mesh, VerticesCm, bClassic ? FString() : PayloadDirectory)
		: TArray<FVector3f>();
	if (!AcWeaponElement::SolveBlade(Hooks, CrystalCm.IsEmpty() ? TConstArrayView<FVector3f>(VerticesCm) : CrystalCm,
			Extent, OutBlade, CrystalCm.IsEmpty() && Mesh ? TConstArrayView<uint32>(Mesh->Indices)
			: TConstArrayView<uint32>()))
	{
		OutError = TEXT("the element's blade did not solve");
		return false;
	}
	if (Mesh)
	{
		AcWeaponElement::FollowCrystal(CrystalCm, OutBlade);
		AcWeaponElement::FindBridges(VerticesCm, Mesh->Indices, OutBlade);
	}
	return true;
}

bool AcAttachStudioElement(AStaticMeshActor& Actor, const FString& Element, const AcWeaponElement::FBlade& Blade,
	float Strength, const FLinearColor& Tint, EShaderPlatform ShaderPlatform, FAcStudioElement& OutElement,
	FString& OutError)
{
	const EAcWeaponElement GameElement = AcStudioWeaponElement(Element);
	UNiagaraSystem* System = AcWeaponElement::LoadSystem(GameElement);
	UStaticMeshComponent* Mesh = Actor.GetStaticMeshComponent();
	if (!System || !Mesh)
	{
		OutError = FString::Printf(TEXT("the %s system did not load (%s)"), AcWeaponElement::GetName(GameElement),
			AcWeaponElement::GetSystemPath(GameElement));
		return false;
	}
#if WITH_EDITORONLY_DATA
	System->WaitForCompilationComplete(false, false);
#endif
	if (!System->IsReadyToRun())
	{
		OutError = FString::Printf(TEXT("the %s system is not ready to run (still compiling, or it failed to)"),
			AcWeaponElement::GetName(GameElement));
		return false;
	}
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(&Actor, NAME_None, RF_Transient);
	Component->SetupAttachment(Mesh);
	Component->SetAutoActivate(false);
	Component->SetAutoDestroy(false);
	// The studio steps it itself, far from any player view that scalability would cull it by.
	Component->SetForceSolo(true);
	Component->SetAllowScalability(false);
	Component->SetVisibleInSceneCaptureOnly(true);
	Component->RegisterComponent();
	Component->SetAsset(System);
	AcWeaponElement::PlaceEffect(*Component, Blade);
	AcWeaponElement::SetIntensity(*Component, 1.0f);
	AcWeaponElement::SetStrength(*Component, Strength);
	AcWeaponElement::SetTint(*Component, Tint);
	Component->Activate(true);
	OutElement.Component = Component;
	OutElement.BladeLengthCm = static_cast<float>(Blade.LengthCm);
	OutElement.Roundness = AcWeaponElement::GetRoundness(Blade);
	OutElement.Strength = Strength;
	OutElement.OverlayHooks = AcWeaponElement::GetOverlayHooks(Blade);
	OutElement.OverlayProfile = AcWeaponElement::GetOverlayProfile(Blade);
	if (UMaterialInterface* Material = AcWeaponElement::LoadOverlay(GameElement))
	{
		UMaterialInstanceDynamic* Overlay = UMaterialInstanceDynamic::Create(Material, &Actor);
		Overlay->SetFlags(RF_Transient);
		AcWeaponElement::SetOverlayTint(*Overlay, Tint);
		AcWeaponElement::DriveOverlay(*Overlay, *Component, 1.0f, Strength, OutElement.BladeLengthCm,
			OutElement.Roundness, OutElement.OverlayHooks, OutElement.OverlayProfile);
		Mesh->SetOverlayMaterial(Overlay);
		OutElement.Overlay = Overlay;
		if (!AcPrepareStudioMaterial(*Overlay, ShaderPlatform, OutError))
		{
			return false;
		}
	}
	TArray<UMaterialInterface*> Materials;
	Component->GetUsedMaterials(Materials);
	for (UMaterialInterface* Material : Materials)
	{
		if (Material && !AcPrepareStudioMaterial(*Material, ShaderPlatform, OutError))
		{
			return false;
		}
	}
	return true;
}

double AcAdvanceStudioElements(TConstArrayView<FAcStudioElement> Elements, double Seconds,
	TFunctionRef<void(double)> Place)
{
	const int32 Steps = FMath::Max(0, FMath::RoundToInt32(Seconds / AcStudioElementStepSeconds));
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		Place((Step + 1) * AcStudioElementStepSeconds);
		for (const FAcStudioElement& Element : Elements)
		{
			if (Element.Component)
			{
				Element.Component->AdvanceSimulation(1, static_cast<float>(AcStudioElementStepSeconds));
			}
		}
	}
	AcFollowStudioElements(Elements);
	return Steps * AcStudioElementStepSeconds;
}

void AcFollowStudioElements(TConstArrayView<FAcStudioElement> Elements)
{
	for (const FAcStudioElement& Element : Elements)
	{
		if (Element.Component && Element.Overlay)
		{
			AcWeaponElement::DriveOverlay(*Element.Overlay, *Element.Component, 1.0f, Element.Strength,
				Element.BladeLengthCm, Element.Roundness, Element.OverlayHooks, Element.OverlayProfile);
		}
	}
}
