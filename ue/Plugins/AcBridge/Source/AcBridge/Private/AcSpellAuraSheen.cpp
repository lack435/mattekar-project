#include "AcSpellAuraSheen.h"

#include "AcParticlePresentation.h"
#include "Components/MeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

static const FName AcSpellAuraSheenTintParameter(TEXT("Tint"));
static const FName AcSpellAuraSheenLevelParameter(TEXT("Level"));
static const FName AcSpellAuraSheenHeightParameter(TEXT("Height"));
static const FName AcSpellAuraSheenFeetParameter(TEXT("Feet"));
static const FName AcSpellAuraSheenAgeParameter(TEXT("Age"));
static const FName AcSpellAuraSheenLaidOverParameter(TEXT("LaidOver"));

UMaterialInstanceDynamic* AcSpellAuraSheen::Create(UMaterialInterface& Material, UObject& Outer,
	const FLinearColor& Tint, float Level, float HeightCm, bool bLaidOver)
{
	UMaterialInstanceDynamic* Sheen = UMaterialInstanceDynamic::Create(&Material, &Outer);
	if (Sheen)
	{
		Sheen->SetVectorParameterValue(AcSpellAuraSheenTintParameter, Tint);
		Sheen->SetScalarParameterValue(AcSpellAuraSheenLevelParameter, Level);
		Sheen->SetScalarParameterValue(AcSpellAuraSheenHeightParameter, HeightCm);
		Sheen->SetScalarParameterValue(AcSpellAuraSheenLaidOverParameter, bLaidOver ? 1.0f : 0.0f);
	}
	return Sheen;
}

void AcSpellAuraSheen::Drive(UMaterialInstanceDynamic& Sheen, const FVector& Feet, float AgeSeconds)
{
	Sheen.SetVectorParameterValue(AcSpellAuraSheenFeetParameter, FLinearColor(FVector3f(Feet)));
	Sheen.SetScalarParameterValue(AcSpellAuraSheenAgeParameter, AgeSeconds);
}

/** A mesh that draws the body: every mesh component but a retail particle's quad, which rides the same actor. */
static bool AcIsBodyMesh(const UMeshComponent& Mesh)
{
	return !Mesh.IsA<UAcParticlePrimitive>();
}

FBox AcSpellAuraSheen::GetBodyBounds(const AActor& Actor)
{
	FBox Bounds(ForceInit);
	const TInlineComponentArray<UMeshComponent*> Meshes(&Actor);
	for (const UMeshComponent* Mesh : Meshes)
	{
		// Hidden ones too: a remastered creature's own rig is hidden, and is still the measure of its size.
		if (AcIsBodyMesh(*Mesh) && Mesh->IsRegistered())
		{
			Bounds += Mesh->Bounds.GetBox();
		}
	}
	return Bounds;
}

double AcSpellAuraSheen::GetBodyHeightCm(const AActor& Actor)
{
	const FBox Bounds = GetBodyBounds(Actor);
	return Bounds.IsValid ? FMath::Clamp(Bounds.Max.Z - Actor.GetActorLocation().Z, 60.0, 800.0) : 180.0;
}

void AcSpellAuraSheen::Apply(AActor& Actor, UMaterialInstanceDynamic& Sheen,
	TConstArrayView<TObjectPtr<UMaterialInterface>> Sheens)
{
	const TInlineComponentArray<UMeshComponent*> Meshes(&Actor);
	for (UMeshComponent* Mesh : Meshes)
	{
		if (!AcIsBodyMesh(*Mesh))
		{
			continue;
		}
		const UMaterialInterface* Worn = Mesh->GetOverlayMaterial();
		bool bTake = !Worn;
		if (Worn && Worn != &Sheen)
		{
			// Another aura's sheen gives way; anything else (a highlight, a frost) is not this effect's to take.
			const UMaterialInstanceDynamic* Other = Cast<UMaterialInstanceDynamic>(Worn);
			bTake = Other && Other->Parent && Sheens.Contains(Other->Parent);
		}
		if (bTake)
		{
			Mesh->SetOverlayMaterial(&Sheen);
		}
	}
}

void AcSpellAuraSheen::Clear(AActor& Actor, const UMaterialInstanceDynamic& Sheen)
{
	const TInlineComponentArray<UMeshComponent*> Meshes(&Actor);
	for (UMeshComponent* Mesh : Meshes)
	{
		if (Mesh->GetOverlayMaterial() == &Sheen)
		{
			Mesh->SetOverlayMaterial(nullptr);
		}
	}
}
