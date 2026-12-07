#include "AcHoltburgSurrounds.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

static const TCHAR* SurroundMeshName(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x0100081C: return TEXT("SM_Surround_hall");
	case 0x01000827: return TEXT("SM_Surround_turret");
	case UAcHoltburgSurrounds::MageExteriorId: return TEXT("SM_Surround_east");
	case 0x01000830: return TEXT("SM_Surround_cottage");
	case 0x01000C17: return TEXT("SM_Surround_hill");
	case 0x01000C1E: return TEXT("SM_Surround_armorer");
	default: return nullptr;
	}
}

bool UAcHoltburgSurrounds::SupportsExterior(uint32 ModelId)
{
	return SurroundMeshName(ModelId) != nullptr;
}

void UAcHoltburgSurrounds::Attach(UStaticMeshComponent& Source, uint32 ModelId)
{
	const bool bMage = ModelId == MageExteriorId;
	const TCHAR* MeshName = SurroundMeshName(ModelId);
	if (!MeshName || !Source.GetOwner()) { return; }
	UAcHoltburgSurrounds* Data = AcTownDecorationAssets::Resolve<UAcHoltburgSurrounds>(bMage ? TEXT("/Game/Mattekar/Rendition/Holtburg/Town/DA_Mage.DA_Mage") : TEXT("/Game/Mattekar/Rendition/Holtburg/Town/DA_Surrounds.DA_Surrounds"));
	if (!Data) { return; }
	for (const FAcHoltburgSurround& Part : Data->Parts)
	{
		if (!Part.Mesh || Part.Mesh->GetFName() != FName(MeshName)) { continue; }
		UStaticMeshComponent* Visual = &Source;
		TInlineComponentArray<UStaticMeshComponent*> Components(Source.GetOwner());
		for (UStaticMeshComponent* Candidate : Components)
		{
			if (Candidate->GetAttachParent() == &Source && Candidate->GetStaticMesh() == Part.Mesh &&
				Candidate->ComponentHasTag(TEXT("MattekarTownSurround"))) { return; }
		}
		for (UStaticMeshComponent* Candidate : Components)
		{
			if (Candidate->ComponentHasTag(TEXT("HoltburgBuildingDetail"))) { Visual = Candidate; break; }
		}
		// Keep the original building if any promoted dressing dependency is absent.
		bool bComplete = true;
		for (const auto& Surface : Part.Surfaces)
		{
			bComplete &= Surface.Material && Surface.Slot >= 0 && Surface.Slot < Visual->GetNumMaterials();
		}
		for (UStaticMesh* Mesh : Part.Additions) { bComplete &= Mesh != nullptr; }
		if (!bComplete) { return; }
		UAcHoltburgPresentationComponent::AddMesh(Source, *Visual, Part.Mesh, EAcPresentationLighting::RetainSource);
		for (const auto& Surface : Part.Surfaces)
		{
			UAcHoltburgPresentationComponent::AddSurface(*Visual, Surface.Slot, Surface.Material);
		}
		for (UStaticMesh* Mesh : Part.Additions)
		{
			UAcHoltburgPresentationComponent::AddMesh(Source, *Visual, Mesh, EAcPresentationLighting::RetainSource);
		}
		return;
	}
}
