#include "AcHoltburgTradeProps.h"
#include "AcAuthoredPropPolicy.h"
#include "AcDarkChamber.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcPrimitiveDataSlots.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Math/RandomStream.h"

void AcHoltburgTradeProps::Attach(UStaticMeshComponent& Source, uint32 ModelId, TConstArrayView<uint32> CellSurfaces,
	const FVector& AcPosition)
{
	if (Source.ComponentHasTag(TEXT("HoltburgTradeProp")))
	{
		return;
	}
	// A model the global authored-prop policy replaces keeps that one owner.
	if (AcAuthoredProp::Role(ModelId) != AcAuthoredProp::ERole::None) { return; }
	for (const FProp& Prop : Props)
	{
		if (Prop.Model != ModelId) { continue; }
		if (UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(*AssetPath(Prop.Name)))
		{
			// Pack the bedding into the earth. Keep the retail anchor, yaw and gameplay collision.
			FTransform Fit = FTransform::Identity;
			float ChamberStraw = 0.f;
			if (ModelId == Hay && AcDungeonAmbientChannels::IsInDungeonCell(Source) && CellSurfaces.Contains(AcDarkChamber::FloorSurface))
			{
				const FRandomStream Random(static_cast<int32>(GetTypeHash(AcPosition)));
				const float Width = Random.FRandRange(.76f, 1.06f);
				const float Length = Random.FRandRange(.82f, 1.08f);
				Fit.SetScale3D(FVector(Width, Length, Random.FRandRange(.57f, .83f)));
				Fit.SetTranslation(FVector(0., 0., -2.));
				ChamberStraw = 1.f + Random.FRand();
			}
			// The existing presentation owner restores it when World Art is Classic.
			UStaticMeshComponent* Visual =
				UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource, NAME_None, Fit);
			if (!Visual) { return; }
			if (ChamberStraw > 0.f)
			{
				Visual->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ChamberStraw, ChamberStraw);
			}
			// Underground it is a prop, not a retail cell shell: the shell's flat fill washes it out.
			if (AcDungeonAmbientChannels::IsInDungeonCell(Source))
			{
				AcDungeonAmbientChannels::SelectProp(*Visual);
			}
			UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
			Source.ComponentTags.Add(TEXT("HoltburgTradeProp"));
		}
		return;
	}
}
