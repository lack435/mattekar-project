#include "AcHoltburgTradeProps.h"
#include "AcWorldSet.h"
#include "AcAuthoredPropPolicy.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

void AcHoltburgTradeProps::Attach(UStaticMeshComponent& Source, uint32 ModelId, uint32 Landblock, bool bInSharedRoom)
{
	if (!AcWorldSet::IsRetailWorld() || Source.ComponentHasTag(TEXT("HoltburgTradeProp")))
	{
		return;
	}
	// A model the global authored-prop policy replaces keeps that one owner.
	if (AcAuthoredProp::Role(ModelId) != AcAuthoredProp::ERole::None) { return; }
	for (const FProp& Prop : Props)
	{
		if (Prop.Model != ModelId) { continue; }
		if (Landblock != 0xA9B4 && !bInSharedRoom && !Prop.bGlobal) { return; }
		if (UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(*AssetPath(Prop.Name)))
		{
			// The client keeps gameplay collision and the exact placement; the drawn prop stops the camera.
			// The existing presentation owner restores it when World Art is Classic.
			UStaticMeshComponent* Visual =
				UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
			if (!Visual) { return; }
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
