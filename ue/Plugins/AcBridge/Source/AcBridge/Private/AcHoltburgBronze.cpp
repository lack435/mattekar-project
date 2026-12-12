#include "AcHoltburgBronze.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

bool AcHoltburgBronze::IsSupported(uint32 ModelOrShape)
{
	return ModelOrShape == ExteriorId || ModelOrShape == MemorialId ||
		(ModelOrShape >= 0x052A0000 && ModelOrShape <= 0x052A0002);
}

static bool IsCompleteBronzeMesh(const UStaticMesh* Mesh)
{
	if (!Mesh || Mesh->GetStaticMaterials().IsEmpty()) { return false; }
	for (const FStaticMaterial& Material : Mesh->GetStaticMaterials())
	{
		if (!Material.MaterialInterface) { return false; }
	}
	return true;
}

void AcHoltburgBronze::Attach(UStaticMeshComponent& Source, uint32 ModelOrShape)
{
	// The callers admit a custom world's shell, memorial or room Environment identical to retail (#7845).
	if (!IsSupported(ModelOrShape) || !Source.GetOwner() ||
		!Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("BronzeMonumentAttached")))
	{
		return;
	}
	if (ModelOrShape == MemorialId)
	{
		UStaticMesh* Memorial = AcTownDecorationAssets::Resolve<UStaticMesh>(MemorialMeshPath);
		if (!IsCompleteBronzeMesh(Memorial)) { return; }
		UAcHoltburgPresentationComponent::ReplaceSource(Source, Memorial, EAcPresentationLighting::RetainSource);
		Source.ComponentTags.Add(TEXT("BronzeMonumentAttached"));
		return;
	}
	UStaticMesh* Pedestal = AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/SM_pedestal"));
	UStaticMesh* Basement = AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/SM_basement"));
	UStaticMesh* Door = AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/SM_bronze_door"));
	if (!IsCompleteBronzeMesh(Pedestal) || !IsCompleteBronzeMesh(Basement) || !IsCompleteBronzeMesh(Door)) { return; }
	// All three native room shapes share the monument's local origin. The saved
	// basement includes their ramp and passage roof; only its main room owns it.
	UStaticMesh* Replacement = ModelOrShape == ExteriorId ? Pedestal :
		(ModelOrShape == 0x052A0000 ? Basement : nullptr);
	UAcHoltburgPresentationComponent::ReplaceSource(Source, Replacement, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("BronzeMonumentAttached"));
}
