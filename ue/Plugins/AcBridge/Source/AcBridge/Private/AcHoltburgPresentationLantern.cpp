#include "AcHoltburgPresentationComponent.h"

#include "AcTownDecorationAssets.h"
#include "AcWorldSet.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

void UAcHoltburgPresentationComponent::AddCottageLantern(UStaticMeshComponent& SourceMesh, uint32 FullCellId)
{
	// This is dressing for one cottage instance, never part of the shared prefab.
	AActor* Actor = SourceMesh.GetOwner();
	if (!AcWorldSet::IsRetailWorld() || FullCellId != 0xBA9E0100 || !Actor || !SourceMesh.GetStaticMesh() ||
		SourceMesh.ComponentHasTag(TEXT("CottageInstanceLanternAttached")))
	{
		return;
	}
	if (const UAcHoltburgPresentationComponent* Existing = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		Existing && Existing->Source != &SourceMesh)
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::CottageLantern))
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Path.ResolveObject());
		if (!Mesh) { return; }
		Meshes.Add(Mesh);
	}
	// Accepted beam mount, measured in this room's native local centimetres. The
	// hanging ring seats one centimetre into the timber; the housing clears the floor.
	const FTransform Mount(FQuat::Identity, FVector(205.007966, -0.003963, 295.086605), FVector(1.000046));
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Part = AddMesh(SourceMesh, SourceMesh, Mesh, EAcPresentationLighting::RetainSource, NAME_None, Mount);
		if (!Part) { return; }
		Part->SetCastShadow(false);
		// A lamp hanging at head height must not catch the camera.
		AcUtil::OptOutOfCameraCollision(*Part);
		Part->ComponentTags.Add(TEXT("CottageInstanceLantern"));
		Part->ComponentTags.Add(TEXT("MattekarLampGlow"));
	}
	UAcHoltburgPresentationComponent* Component = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	// The accepted 020001BD lantern has linear RGB 250/215/156, base intensity
	// 100 and a 7.5 m scaled range, shared with authored interior torches. The native
	// service supplies live exposure compensation, falloff, source radius and flicker.
	Component->LanternLight = Component->AddFixtureLight(SourceMesh,
		Mount.TransformPosition(FVector(0, 0, -36)), FLinearColor(250.0f / 255.0f, 215.0f / 255.0f, 156.0f / 255.0f));
	Component->LanternLight->ComponentTags.Add(TEXT("CottageInstanceLantern"));
	SourceMesh.ComponentTags.Add(TEXT("CottageInstanceLanternAttached"));
}
