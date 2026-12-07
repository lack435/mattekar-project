#include "AcOlthoiHive.h"
#include "AcOlthoiTunnel.h"
#include "AcOlthoiHiveMotion.h"
#include "AcOlthoiGallery.h"
#include "AcOlthoiWholeRoom.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "AcBridgeLog.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcMeshCollision.h"

static const TCHAR* FlatCrownMaterialPath = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines/M_flat_crown");

TArray<FSoftObjectPath> AcOlthoiHive::AssetPaths()
{
	TArray<FSoftObjectPath> Result{AcTownDecorationAssets::ObjectPath(FString(AssetRoot)+TEXT("DA_HiveStyle"))};
	Result.Append(AcOlthoiTunnel::AssetPaths());
	Result.Append(AcOlthoiGallery::AssetPaths());
	Result.Add(AcTownDecorationAssets::ObjectPath(FlatCrownMaterialPath));
	return Result;
}

static bool BindFlatCrown(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots)
{
	UMaterialInterface* Ceiling = AcTownDecorationAssets::Resolve<UMaterialInterface>(FlatCrownMaterialPath);
	if (!Ceiling)
	{
		return false;
	}
	TArray<int32> Indices;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const FName* Slot = Slots.FindKey(Patch.Slot);
		const int32 Index = Slot ? Shell.GetMaterialIndex(*Slot) : INDEX_NONE;
		if (Index == INDEX_NONE || !Shell.GetMaterial(Index))
		{
			return false;
		}
		Indices.AddUnique(Index);
	}
	UMaterialInstanceDynamic* Finish = UMaterialInstanceDynamic::Create(Ceiling, &Shell);
	if (!Finish)
	{
		return false;
	}
	// The generated gallery projects in landblock centimetres, with Y reflected into UE.
	Finish->SetVectorParameterValue(TEXT("CrownCellOriginCm"), FLinearColor(Cell.AcPos.X * 100, -Cell.AcPos.Y * 100, 0));
	for (const int32 Index : Indices)
	{
		UAcHoltburgPresentationComponent::AddSurface(Shell, Index, Finish);
	}
	Shell.ComponentTags.Add(TEXT("MattekarOlthoiHiveBound"));
	Shell.ComponentTags.Add(TEXT("OlthoiHive.FlatCrown"));
	return true;
}

bool AcOlthoiHive::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName,int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (AcOlthoiTunnel::IsStyled(Cell))
	{
		return AcOlthoiTunnel::Attach(Shell, Cell, Slots, FindCell);
	}
	if (Shell.ComponentHasTag(TEXT("MattekarOlthoiHiveBound"))) { return true; }
	const FName Name=Select(Cell,FindCell);
	if (Name == FlatCrown)
	{
		return BindFlatCrown(Shell, Cell, Slots);
	}
	UAcOlthoiHiveStyle* Style=AcTownDecorationAssets::Resolve<UAcOlthoiHiveStyle>(FString(AssetRoot)+TEXT("DA_HiveStyle"));
	if (Name.IsNone() || !Style || !Style->IsComplete() || !AcOlthoiGallery::AreAssetsReady()) { return false; }
	const FAcOlthoiHiveGroup* Group=Style->FindGroup(Name);
	if (!Group) { return false; }
	TArray<TPair<int32,UMaterialInterface*>> Bindings;
	for (const TPair<FName,int32>& Slot : Slots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot.Value)) { return false; }
		const uint32 Finish=Cell.Surfaces[Slot.Value];
		if (Finish<0x080004C6 || Finish>0x080004C9 || Finish==0x080004C8) { continue; }
		const int32 Material=Shell.GetMaterialIndex(Slot.Key);
		if (Material==INDEX_NONE || !Shell.GetMaterial(Material)) { return false; }
		Bindings.Emplace(Material,Group->NativeFloor && Finish==0x080004C6?Group->NativeFloor.Get():Style->FindHidden());
	}
	if (Bindings.IsEmpty()) { return false; }
	TArray<UStaticMeshComponent*> Added; UStaticMeshComponent* Anchor=nullptr;
	for (const FAcOlthoiHivePiece& Piece : Group->Pieces)
	{
		const int32 PieceIndex=Added.Num();
		const EAcPresentationLighting Lighting=Piece.bArchitecture && !Group->NativeFloor?
			EAcPresentationLighting::AuthoredArchitecture:EAcPresentationLighting::RetainSource;
		UStaticMeshComponent* Component=UAcHoltburgPresentationComponent::AddMesh(Shell,Shell,Piece.Mesh,Lighting,NAME_None,Piece.Transform);
		if (!Component)
		{
			for (UStaticMeshComponent* Created : Added) { Created->DestroyComponent(); }
			return false;
		}
		Added.Add(Component); Component->ComponentTags.Add(TEXT("MattekarOlthoiHive")); Component->ComponentTags.Add(Piece.Name);
		const bool bEmitter=Group->Lights.ContainsByPredicate([PieceIndex](const FAcOlthoiHiveLight& Light) { return Light.Piece==PieceIndex; });
		if (bEmitter) { Component->SetLightingChannels(true,false,false); }
		if (bEmitter && Group->Lights.ContainsByPredicate([PieceIndex](const FAcOlthoiHiveLight& Light)
			{ return Light.Piece==PieceIndex && Light.MotionIndex!=INDEX_NONE; })) { Component->SetCastShadow(false); }
		if (Piece.bArchitecture && !Anchor) { Anchor=Component; }
		if (!Piece.bArchitecture) { AcUtil::OptOutOfCameraCollision(*Component); }
		Component->SetEvaluateWorldPositionOffset(true);
		if (!Piece.Scalars.IsEmpty() || !Piece.Vectors.IsEmpty())
		{
			if (UMaterialInstanceDynamic* Material=Component->CreateDynamicMaterialInstance(0))
			{
				for (const TPair<FName,float>& Parameter : Piece.Scalars) { Material->SetScalarParameterValue(Parameter.Key,Parameter.Value); }
				for (const TPair<FName,FLinearColor>& Parameter : Piece.Vectors) { Material->SetVectorParameterValue(Parameter.Key,Parameter.Value); }
			}
			Component->SetCastShadow(false);
		}
	}
	if (!AcOlthoiGallery::Attach(Shell, Cell, Name, Added))
	{
		for (UStaticMeshComponent* Created : Added) { Created->DestroyComponent(); }
		return false;
	}
	for (const TPair<int32,UMaterialInterface*>& Binding : Bindings) { UAcHoltburgPresentationComponent::AddSurface(Shell,Binding.Key,Binding.Value); }
	if (Anchor && !Group->Lights.IsEmpty())
	{
		UAcOlthoiHiveMotion* Motion=NewObject<UAcOlthoiHiveMotion>(Shell.GetOwner());
		Motion->Initialize(Shell,*Anchor,*Group,Added); Motion->RegisterComponent();
	}
	Shell.ComponentTags.Add(TEXT("MattekarOlthoiHiveBound"));
	Shell.ComponentTags.Add(FName(*(TEXT("OlthoiHive.")+Name.ToString())));
	// A mouth keeps its native floor: partial, so it keeps its retail lights (#4225).
	if (!Group->NativeFloor) { AcOlthoiWholeRoom::Mark(Shell); }
	UE_LOG(LogAcWorldStream,Verbose,TEXT("OlthoiHive: shape %08X group %s, %d saved pieces"),Cell.ShapeKey,*Name.ToString(),Added.Num());
	return true;
}
