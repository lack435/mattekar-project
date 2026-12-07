#include "AcTextureScroll.h"

#include "AcParticlePresentation.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"

static float ReadSlot(const UPrimitiveComponent& Component, int32 Index)
{
	const TArray<float>& Data = Component.GetCustomPrimitiveData().Data;
	return Data.IsValidIndex(Index) ? Data[Index] : 0.f;
}

FVector2f AcTextureScroll::Get(const UPrimitiveComponent& Component)
{
	return FVector2f(ReadSlot(Component, URateIndex), ReadSlot(Component, VRateIndex));
}

void AcTextureScroll::Apply(UPrimitiveComponent& Component, const FVector2f& Rate)
{
	// Every call would otherwise push the primitive's data to the renderer again; the mirror reconciles each frame.
	if (Get(Component) == Rate)
	{
		return;
	}
	Component.SetCustomPrimitiveDataFloat(URateIndex, Rate.X);
	Component.SetCustomPrimitiveDataFloat(VRateIndex, Rate.Y);
}

void AcTextureScroll::ApplyToActor(AActor& Actor, const FVector2f& Rate)
{
	TInlineComponentArray<UStaticMeshComponent*> Meshes(&Actor);
	for (UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh && !Mesh->IsA<UAcParticlePrimitive>())
		{
			Apply(*Mesh, Rate);
		}
	}
}
