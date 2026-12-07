#include "AcSanctuaryCourtyardPaving.h"

#include "AcRemasterSourceMaterials.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static constexpr const TCHAR* PavingMesh = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/CourtyardPaving/SM_courtyard_paving");
static constexpr const TCHAR* PavingFinish = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Coastal/M_Paving");
static constexpr const TCHAR* SlabFinish = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_2");

bool AcSanctuaryCourtyardPaving::IsSupported(uint32 Identity)
{
	return Identity == 0x010011C6 || Identity == 0x02000429;
}

TArray<FSoftObjectPath> AcSanctuaryCourtyardPaving::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(PavingMesh), AcTownDecorationAssets::ObjectPath(PavingFinish),
		AcTownDecorationAssets::ObjectPath(SlabFinish)};
}

TArray<UStaticMeshComponent*> AcSanctuaryCourtyardPaving::Attach(UMeshComponent& Source, uint32 Identity)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound")))
	{
		return {};
	}
	UStaticMeshComponent* Native = Cast<UStaticMeshComponent>(&Source);
	if (!Native || !Native->GetStaticMesh() || Source.GetNumMaterials() == 0)
	{
		return {};
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(PavingMesh);
	UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(PavingFinish);
	UMaterialInterface* Stone = AcTownDecorationAssets::Resolve<UMaterialInterface>(SlabFinish);
	if (!Mesh || !Finish || !Stone || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().Num() != 1 ||
		Mesh->GetMaterial(0) != Finish)
	{
		return {};
	}
	UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
		EAcPresentationLighting::RetainSource);
	if (!Piece)
	{
		return {};
	}
	// The continuous native slab remains the GI and collision owner below the shallow stones.
	Piece->SetAffectDistanceFieldLighting(false);
	Piece->SetAffectDynamicIndirectLighting(false);
	Piece->ComponentTags.Add(TEXT("SanctuaryCourtyardPavingAuthored"));
	AcRemasterSourceMaterials::Visit(Source, [&Source, Stone](int32 Slot)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Stone);
	});
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return {Piece};
}
