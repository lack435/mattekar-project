#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiTunnelExtensions.h"
#include "AcOlthoiTunnelTransitions.h"
#include "AcOlthoiTunnelVeins.h"
#include "AcOlthoiLightOrganComponent.h"
#include "AcOlthoiGallery.h"
#include "AcOlthoiWholeRoom.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Util/AcMeshCollision.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

static FString TunnelAsset(const FString& Name)
{
	return FString(AcOlthoiTunnel::AssetRoot) + Name;
}

static TArray<FString> FloorParts(FName Profile)
{
	TArray<FString> Result{TEXT("ground"), TEXT("roots"), TEXT("veins")};
	if (Profile == TEXT("bend") || Profile == TEXT("junction"))
	{
		Result.Append({TEXT("roots_2"), TEXT("veins_2")});
	}
	if (Profile == TEXT("junction"))
	{
		Result.Append({TEXT("roots_3"), TEXT("roots_4"), TEXT("roots_5"), TEXT("veins_3")});
	}
	return Result;
}

TArray<FSoftObjectPath> AcOlthoiTunnel::AssetPaths()
{
	TArray<FSoftObjectPath> Result{AcTownDecorationAssets::ObjectPath(TunnelAsset(TEXT("M_infill")))};
	for (const FProfile& Profile : Profiles())
	{
		for (const FWall& Wall : Profile.Walls)
		{
			Result.AddUnique(AcTownDecorationAssets::ObjectPath(TunnelAsset(TEXT("SM_") + Profile.MeshFamily().ToString() + TEXT("_") + Wall.Name.ToString())));
		}
		for (const TCHAR* Part : {TEXT("bed"), TEXT("veins")})
		{
			Result.AddUnique(AcTownDecorationAssets::ObjectPath(TunnelAsset(TEXT("SM_") + Profile.MeshFamily().ToString() + TEXT("_") + Part)));
		}
		for (const FString& Part : FloorParts(Profile.Name))
		{
			Result.AddUnique(AcTownDecorationAssets::ObjectPath(TunnelAsset(TEXT("SM_") + Profile.MeshFamily().ToString() + TEXT("_floor_") + Part)));
		}
	}
	Result.Append(UAcOlthoiLightOrganComponent::AssetPaths());
	Result.Append(AcOlthoiTunnelExtensions::AssetPaths());
	Result.Append(AcOlthoiTunnelTransitions::AssetPaths());
	return Result;
}

bool AcOlthoiTunnel::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (AcOlthoiTunnelTransitions::FindProfile(Cell))
	{
		return AcOlthoiTunnelTransitions::Attach(Shell, Cell, Slots, FindCell);
	}
	if (AcOlthoiTunnelExtensions::FindProfile(Cell))
	{
		return AcOlthoiTunnelExtensions::Attach(Shell, Cell, Slots, FindCell);
	}
	if (Shell.ComponentHasTag(TEXT("MattekarOlthoiTunnelBound")))
	{
		return true;
	}
	const FProfile* Profile = FindProfile(Cell);
	const FName Gallery = AcOlthoiGallery::CeilingGroup(Cell, FindCell);
	UMaterialInterface* Infill = AcTownDecorationAssets::Resolve<UMaterialInterface>(TunnelAsset(TEXT("M_infill")));
	if (!Profile || !Infill || !UAcOlthoiLightOrganComponent::AreAssetsReady() ||
		(!Gallery.IsNone() && !AcOlthoiGallery::AreAssetsReady()))
	{
		return false;
	}
	const FProfile* Donor = Profiles().FindByPredicate([Profile](const FProfile& Candidate)
	{
		return Candidate.Name == Profile->Name && Candidate.Repetitions == 1;
	});
	const TArray<FTransform> Frames = MeshFrames(*Profile);
	if (!Donor || Frames.IsEmpty())
	{
		return false;
	}
	TArray<int32> Bindings;
	for (const TPair<FName, int32>& Slot : Slots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot.Value))
		{
			return false;
		}
		const uint32 Finish = Cell.Surfaces[Slot.Value];
		if (Finish == 0x08000110 || Finish == 0x08000111)
		{
			const int32 Index = Shell.GetMaterialIndex(Slot.Key);
			if (Index == INDEX_NONE || !Shell.GetMaterial(Index))
			{
				return false;
			}
			Bindings.AddUnique(Index);
		}
	}
	if (Bindings.Num() != 2)
	{
		return false;
	}
	const FVector AbsoluteOffset = Shell.GetComponentLocation() + FVector(Shell.GetWorld()->OriginLocation) - Cell.AcPos * FVector(100, -100, 100);
	TArray<FVeinField> Fields;
	TArray<UStaticMesh*> Meshes;
	for (int32 Segment = 0; Segment < Frames.Num(); ++Segment)
	{
		for (int32 Index = 0; Index < Profile->Walls.Num(); ++Index)
		{
			const FWall& Wall = Profile->Walls[Index];
			const bool bReverse = Wall.Ports[0].Y > Wall.Ports[1].Y;
			const int32 Step = bReverse ? Frames.Num() - 1 - Segment : Segment;
			const double Length = Wall.Length / Frames.Num();
			FVeinField Field;
			if (!MakeVeinField(Cell, Wall, FVector2D(Step * Length, (Step + 1) * Length), Donor->Walls[Index].Length,
				AbsoluteOffset, FindCell, Field))
			{
				return false;
			}
			Fields.Add(MoveTemp(Field));
		}
	}
	for (const FWall& Wall : Donor->Walls)
	{
		Meshes.Add(AcTownDecorationAssets::Resolve<UStaticMesh>(TunnelAsset(TEXT("SM_") + Profile->MeshFamily().ToString() + TEXT("_") + Wall.Name.ToString())));
	}
	for (const TCHAR* Part : {TEXT("bed"), TEXT("veins")})
	{
		Meshes.Add(AcTownDecorationAssets::Resolve<UStaticMesh>(TunnelAsset(TEXT("SM_") + Profile->MeshFamily().ToString() + TEXT("_") + Part)));
	}
	const int32 ArchitectureCount = Meshes.Num();
	const TArray<FString> FloorNames = FloorParts(Profile->Name);
	for (const FString& Part : FloorNames)
	{
		Meshes.Add(AcTownDecorationAssets::Resolve<UStaticMesh>(TunnelAsset(TEXT("SM_") + Profile->MeshFamily().ToString() + TEXT("_floor_") + Part)));
	}
	if (Meshes.Contains(nullptr))
	{
		return false;
	}
	TArray<UStaticMeshComponent*> Added;
	for (int32 Segment = 0; Segment < Frames.Num(); ++Segment)
	{
		for (int32 Index = 0; Index < Meshes.Num(); ++Index)
		{
			const bool bFloor = Index >= ArchitectureCount;
			UStaticMeshComponent* Component = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Meshes[Index],
				bFloor ? EAcPresentationLighting::SourceProxy : EAcPresentationLighting::AuthoredArchitecture, NAME_None, Frames[Segment]);
			if (!Component)
			{
				for (UStaticMeshComponent* Created : Added)
				{
					Created->DestroyComponent();
				}
				return false;
			}
			Added.Add(Component);
			if (!Gallery.IsNone() && Index == Donor->Walls.Num())
			{
				Component->SetMaterial(0, AcOlthoiGallery::CeilingMaterial());
			}
			Component->ComponentTags.Add(TEXT("MattekarOlthoiTunnel"));
			Component->ComponentTags.Add(Profile->MeshFamily());
			if (bFloor)
			{
				Component->ComponentTags.Add(TEXT("MattekarOlthoiTunnelFloor"));
				AcUtil::OptOutOfCameraCollision(*Component);
				if (FloorNames[Index - ArchitectureCount] == TEXT("ground"))
				{
					Component->SetCastShadow(false);
				}
			}
			if (Index < Donor->Walls.Num())
			{
				UMaterialInstanceDynamic* Material = Component->CreateDynamicMaterialInstance(0);
				if (!Material)
				{
					for (UStaticMeshComponent* Created : Added)
					{
						Created->DestroyComponent();
					}
					return false;
				}
				const FVeinField& Field = Fields[Segment * Donor->Walls.Num() + Index];
				Material->SetVectorParameterValue(TEXT("VeinBoundsA"), FLinearColor(Field.Bounds[0], Field.Bounds[1], Field.Bounds[2], Field.Bounds[3]));
				Material->SetVectorParameterValue(TEXT("VeinBoundsB"), FLinearColor(Field.Bounds[4], Field.Bounds[5], 0, 0));
				Material->SetVectorParameterValue(TEXT("VeinGesturesA"), FLinearColor(Field.Gestures[0], Field.Gestures[1], Field.Gestures[2], Field.Gestures[3]));
				Material->SetVectorParameterValue(TEXT("VeinGesturesB"), FLinearColor(Field.Gestures[4], 0, 0, 0));
				Material->SetScalarParameterValue(TEXT("BaySpineEnabled"), Profile->Name == TEXT("arm_y") && Donor->Walls[Index].Name == TEXT("right") ? 1 : 0);
				Material->SetScalarParameterValue(TEXT("BayWorldAlongX"), FMath::Abs(FMath::Abs(FMath::Fmod(Shell.GetComponentRotation().Yaw, 180.0)) - 90) < .1 ? 1 : 0);
			}
		}
	}
	if (!AcOlthoiGallery::Attach(Shell, Cell, Gallery, Added) ||
		!UAcOlthoiLightOrganComponent::Attach(Shell, Cell, Profile->Grade == 0. ? Profile->MeshFamily() : Profile->Name,
			Frames[Frames.Num() / 2], Profile->Grade))
	{
		for (UStaticMeshComponent* Created : Added)
		{
			Created->DestroyComponent();
		}
		return false;
	}
	for (int32 Slot : Bindings)
	{
		UAcHoltburgPresentationComponent::AddSurface(Shell, Slot, Infill);
	}
	Shell.ComponentTags.Add(TEXT("MattekarOlthoiTunnelBound"));
	if (Profile->Name == TEXT("bend"))
	{
		Shell.ComponentTags.AddUnique(BendTag);
	}
	else if (Profile->MeshFamily() == TEXT("junction"))
	{
		Shell.ComponentTags.AddUnique(JunctionTag);
	}
	else if (Profile->Name == TEXT("arm_y") && Profile->Repetitions == 1)
	{
		Shell.ComponentTags.AddUnique(SingleArmYTag);
	}
	AcOlthoiWholeRoom::Mark(Shell);
	return true;
}
