#include "AcLanternIronwork.h"

#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "AcChandelierChain.h"
#include "AcDungeonAmbientChannels.h"
#include "AcPrefabLightSlots.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

// The chain unit and the ceiling plate keep the chandelier's frame. Lowered so the bottom link runs through
// the lantern's ring; the plate stands a chain section higher, as the chandelier's own drop chain hangs from it.
static constexpr double AcLanternChainOffsetCm = -163.4;

TArray<AcLanternIronwork::FPart> AcLanternIronwork::Parts(EAcLanternFixing Fixing)
{
	if (Fixing == EAcLanternFixing::None) { return {}; }
	if (Fixing == EAcLanternFixing::Bracket)
	{
		return {{AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampBracket")), 0.0}};
	}
	const FString Chandelier = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_hex_chandelier_");
	TArray<FPart> Pieces{{AcTownDecorationAssets::ObjectPath(Chandelier + TEXT("link_chain")), AcLanternChainOffsetCm}};
	if (Fixing == EAcLanternFixing::CeilingChain)
	{
		for (const TCHAR* Piece : {TEXT("plate_iron"), TEXT("plate_edge"), TEXT("plate_fitting")})
		{
			Pieces.Add({AcTownDecorationAssets::ObjectPath(Chandelier + Piece), AcLanternChainOffsetCm + AcChandelierChain::SectionCm});
		}
	}
	return Pieces;
}

UStaticMeshComponent* AcLanternIronwork::Create(USceneComponent& Lantern, UStaticMesh& Mesh)
{
	UStaticMeshComponent* Iron = NewObject<UStaticMeshComponent>(Lantern.GetOwner());
	Lantern.GetOwner()->AddInstanceComponent(Iron);
	Iron->SetupAttachment(&Lantern);
	Iron->SetStaticMesh(&Mesh);
	// As the lantern's own housing: thin iron beside the flame, never in the camera's way.
	Iron->SetCastShadow(false);
	Iron->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Iron->SetGenerateOverlapEvents(false);
	Iron->SetCanEverAffectNavigation(false);
	AcUtil::OptOutOfCameraCollision(*Iron);
	AcDungeonAmbientChannels::SelectProp(*Iron);
	return Iron;
}

void UAcAuthoredPropComponent::HoldLantern(const UMeshComponent& Source, EAcLanternFixing Fixing, const FTransform& Held)
{
	TInlineComponentArray<UAcAuthoredPropComponent*> Props(Source.GetOwner());
	for (UAcAuthoredPropComponent* Prop : Props)
	{
		if (Prop->Source != &Source || AcAuthoredProp::Role(Prop->Identity) != AcAuthoredProp::ERole::WallLantern) { continue; }
		if (!ensureMsgf(!Prop->PresentationLoad.IsRequested(), TEXT("a lantern is held before its parts load"))) { continue; }
		Prop->LanternFixing = Fixing;
		Prop->LanternHeld = Held.GetRelativeTransform(Source.GetComponentTransform());
	}
}

void UAcAuthoredPropComponent::LoadLanternIronwork()
{
	const FTransform Mount = PartMount();
	for (const AcLanternIronwork::FPart& Piece : AcLanternIronwork::Parts(LanternFixing))
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Piece.Mesh.ResolveObject());
		if (!Mesh)
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Lantern %s: no ironwork mesh %s"), *Source->GetPathName(), *Piece.Mesh.ToString());
			continue;
		}
		UStaticMeshComponent* Iron = AcLanternIronwork::Create(*Source, *Mesh);
		Iron->SetMobility(EComponentMobility::Movable);
		Iron->SetRelativeTransform(FTransform(FVector(0.0, 0.0, Piece.OffsetCm)) * Mount);
		Iron->SetAffectDistanceFieldLighting(false);
		Iron->SetAffectDynamicIndirectLighting(false);
		Iron->ComponentTags.Add(TEXT("MattekarAuthoredProp"));
		Iron->SetVisibility(false);
		Iron->RegisterComponent();
		LanternIronwork.Add(Iron);
	}
}

void UAcAuthoredPropComponent::ShowLanternIronwork(bool bShown)
{
	for (UStaticMeshComponent* Iron : LanternIronwork)
	{
		if (IsValid(Iron)) { Iron->SetVisibility(bShown); }
	}
}
