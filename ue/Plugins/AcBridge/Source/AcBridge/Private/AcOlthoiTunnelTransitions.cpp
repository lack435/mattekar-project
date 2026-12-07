#include "AcOlthoiTunnelTransitions.h"
#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiTunnelVeins.h"
#include "AcOlthoiLightOrganComponent.h"
#include "AcDungeonShellGeometry.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcMeshCollision.h"

namespace
{
struct FTransitionFit
{
	AcOlthoiTunnel::FProfile Profile;
	TArray<FVector> Points;
	FTransform Rotation = FTransform::Identity;
};
}

static const double TransitionStations[] = {0., 151., 302., 500.};

// Gallery chitin and tunnel chitin both occur on the lower sides of this open shell.
static uint32 TransitionFinish(uint32 Surface)
{
	return Surface == 0x080004C7u ? 0x08000110u : Surface;
}

static FString TransitionAsset(const FString& Name)
{
	return FString(AcOlthoiTunnel::AssetRoot) + Name;
}

static FTransform TransitionBay(int32 Index)
{
	const double Scale = (TransitionStations[Index + 1] - TransitionStations[Index]) / 198.;
	return FTransform(FQuat::Identity, FVector(0, TransitionStations[Index] - 302. * Scale, 0), FVector(1, Scale, 1));
}

static const TArray<FTransitionFit>& TransitionFits()
{
	static const TArray<FTransitionFit> Fits = []
	{
		TArray<FTransitionFit> Result;
		for (int32 Quarter = 0; Quarter < 4; ++Quarter)
		{
			FTransitionFit Fit;
			Fit.Rotation = FTransform(FRotator(0, Quarter * 90., 0));
			Fit.Profile.Name = FName(*FString::Printf(TEXT("room_transition_%d"), Quarter));
			for (const FVector2D& Level : TArray<FVector2D>{{230, 0}, {266.667, 210}, {233.928, 300}})
			{
				for (double Sign : {-1., 1.})
				{
					Fit.Points.Add(Fit.Rotation.TransformPosition(FVector(Sign * Level.X, Level.Y / .6, Level.Y)));
					if (Level.Y < 300.) { Fit.Points.Add(Fit.Rotation.TransformPosition(FVector(Sign * Level.X, 500, Level.Y))); }
				}
			}
			for (double Minimum : {0., 500.})
			{
				FBox Bounds(EForceInit::ForceInit);
				for (double X : {-266.67, 266.67})
				{
					for (double Y : {Minimum, 500.})
					{
						for (double Z : {0., 300.}) { Bounds += Fit.Rotation.TransformPosition(FVector(X, Y, Z)) * FVector(.01, -.01, .01); }
					}
				}
				Fit.Profile.Openings.Add(Bounds);
			}
			for (const AcOlthoiTunnel::FWall& Donor : AcOlthoiTunnel::Profiles()[0].Walls)
			{
				AcOlthoiTunnel::FWall Wall;
				Wall.Name = Donor.Name;
				Wall.Length = 500.;
				const bool bReverse = Donor.Ports[0].Y > Donor.Ports[1].Y;
				const double Sign = Donor.Ports[0].X < 0 ? -1. : 1.;
				const FVector Room(Sign * 230., 0, 0);
				const FVector Tunnel(Sign * 266.67, 500, 210);
				Wall.Ports = {Fit.Rotation.TransformPosition(bReverse ? Tunnel : Room), Fit.Rotation.TransformPosition(bReverse ? Room : Tunnel)};
				for (int32 Step = 0; Step < 3; ++Step)
				{
					const int32 Index = bReverse ? 2 - Step : Step;
					const FTransform Bay = TransitionBay(Index);
					for (const FVector& Anchor : Donor.Anchors)
					{
						FVector Point = Bay.TransformPosition(Anchor);
						Wall.Stations.Add(bReverse ? 500. - Point.Y : Point.Y);
						Point.Z = FMath::Min(Point.Z, .6 * Point.Y);
						Wall.Anchors.Add(Fit.Rotation.TransformPosition(Point));
					}
				}
				Fit.Profile.Walls.Add(MoveTemp(Wall));
			}
			Result.Add(MoveTemp(Fit));
		}
		return Result;
	}();
	return Fits;
}

static const FTransitionFit* FindTransitionFit(const FAcEnvCell& Cell)
{
	if (Cell.Portals.Num() != 2 || Cell.Patches.IsEmpty()) { return nullptr; }
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const uint32 Finish = Patch.Normal.Z > .999 ? 0x08000112u : Patch.Normal.Z > 0 ? 0x08000110u : 0x08000111u;
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || TransitionFinish(Cell.Surfaces[Patch.Slot]) != Finish) { return nullptr; }
	}
	return TransitionFits().FindByPredicate([&Cell](const FTransitionFit& Fit)
	{
		for (const FBox& Opening : Fit.Profile.Openings)
		{
			if (!Cell.Portals.ContainsByPredicate([&Opening](const FAcEnvCellPortal& Portal)
				{ return Portal.bHasBounds && Portal.Min.Equals(Opening.Min, .002) && Portal.Max.Equals(Opening.Max, .002); })) { return false; }
		}
		return AcDungeonShellGeometry::Matches(Cell.Patches, Fit.Points, [&Fit](const FPlane& Plane, double Area)
		{
			const FVector Normal = Fit.Rotation.InverseTransformVectorNoScale(FVector(Plane.X, Plane.Y, Plane.Z));
			return Normal.Y > .999 || (Normal.Z > .8 && Normal.Y < -.5) ? 0. : Area;
		});
	});
}

const AcOlthoiTunnel::FProfile* AcOlthoiTunnelTransitions::FindProfile(const FAcEnvCell& Cell)
{
	const FTransitionFit* Fit = FindTransitionFit(Cell);
	return Fit ? &Fit->Profile : nullptr;
}

TArray<FSoftObjectPath> AcOlthoiTunnelTransitions::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("SM_room_transition_left"), TEXT("SM_room_transition_right"), TEXT("M_native_ground")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(TransitionAsset(Name)));
	}
	return Result;
}

bool AcOlthoiTunnelTransitions::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Shell.ComponentHasTag(TEXT("MattekarOlthoiTunnelTransitionBound"))) { return true; }
	const FTransitionFit* Fit = FindTransitionFit(Cell);
	UMaterialInterface* Infill = AcTownDecorationAssets::Resolve<UMaterialInterface>(TransitionAsset(TEXT("M_infill")));
	UMaterialInterface* Ground = AcTownDecorationAssets::Resolve<UMaterialInterface>(TransitionAsset(TEXT("M_native_ground")));
	if (!Fit || !Infill || !Ground || !UAcOlthoiLightOrganComponent::AreAssetsReady()) { return false; }
	TArray<TPair<int32, UMaterialInterface*>> Bindings;
	for (const TPair<FName, int32>& Slot : Slots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot.Value)) { return false; }
		if (!Cell.Patches.ContainsByPredicate([&Slot](const FAcEnvCellPatch& Patch) { return Patch.Slot == Slot.Value; })) { continue; }
		const uint32 Finish = TransitionFinish(Cell.Surfaces[Slot.Value]);
		const int32 Index = Shell.GetMaterialIndex(Slot.Key);
		if (Index == INDEX_NONE || !Shell.GetMaterial(Index)) { return false; }
		Bindings.Emplace(Index, Finish == 0x08000112 ? Ground : Infill);
	}
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Slots.FindKey(Patch.Slot)) { return false; }
	}
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Name : {TEXT("SM_room_transition_left"), TEXT("SM_room_transition_right"), TEXT("SM_arm_y_floor_ground"),
		TEXT("SM_arm_y_floor_roots"), TEXT("SM_arm_y_floor_veins")})
	{
		Meshes.Add(AcTownDecorationAssets::Resolve<UStaticMesh>(TransitionAsset(Name)));
	}
	if (Meshes.Contains(nullptr)) { return false; }
	const FVector Offset = Shell.GetComponentLocation() + FVector(Shell.GetWorld()->OriginLocation) - Cell.AcPos * FVector(100, -100, 100);
	TArray<AcOlthoiTunnel::FVeinField> Fields;
	for (const AcOlthoiTunnel::FWall& Wall : Fit->Profile.Walls)
	{
		AcOlthoiTunnel::FVeinField Field;
		if (!AcOlthoiTunnel::MakeVeinField(Cell, Wall, FVector2D(0, 500), 500, Offset, FindCell, Field)) { return false; }
		Fields.Add(MoveTemp(Field));
	}
	TArray<UStaticMeshComponent*> Added;
	for (int32 Index = 0; Index < 11; ++Index)
	{
		const bool bFloor = Index >= 2;
		const int32 Part = bFloor ? 2 + (Index - 2) % 3 : Index;
		const FTransform Frame = bFloor ? TransitionBay((Index - 2) / 3) * Fit->Rotation : Fit->Rotation;
		// Partial cladding retains the native bank/floor as its GI and collision backing.
		UStaticMeshComponent* Component = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Meshes[Part], EAcPresentationLighting::SourceProxy, NAME_None, Frame);
		if (!Component) { for (UStaticMeshComponent* Previous : Added) { Previous->DestroyComponent(); } return false; }
		Added.Add(Component);
		Component->ComponentTags.Append({TEXT("MattekarOlthoiTunnel"), TEXT("MattekarOlthoiTunnelTransition"), Fit->Profile.Name});
		if (bFloor) { Component->ComponentTags.Add(TEXT("MattekarOlthoiTunnelFloor")); AcUtil::OptOutOfCameraCollision(*Component); }
		if (Part == 2) { Component->SetCastShadow(false); }
		if (!bFloor)
		{
			UMaterialInstanceDynamic* Material = Component->CreateDynamicMaterialInstance(0);
			if (!Material) { for (UStaticMeshComponent* Previous : Added) { Previous->DestroyComponent(); } return false; }
			const AcOlthoiTunnel::FVeinField& Field = Fields[Index];
			Material->SetVectorParameterValue(TEXT("VeinBoundsA"), FLinearColor(Field.Bounds[0], Field.Bounds[1], Field.Bounds[2], Field.Bounds[3]));
			Material->SetVectorParameterValue(TEXT("VeinBoundsB"), FLinearColor(Field.Bounds[4], Field.Bounds[5], 0, 0));
			Material->SetVectorParameterValue(TEXT("VeinGesturesA"), FLinearColor(Field.Gestures[0], Field.Gestures[1], Field.Gestures[2], Field.Gestures[3]));
			Material->SetVectorParameterValue(TEXT("VeinGesturesB"), FLinearColor(Field.Gestures[4], 0, 0, 0));
		}
	}
	if (!UAcOlthoiLightOrganComponent::Attach(Shell, Cell, TEXT("room_transition"), Fit->Rotation))
	{
		for (UStaticMeshComponent* Previous : Added) { Previous->DestroyComponent(); }
		return false;
	}
	for (const TPair<int32, UMaterialInterface*>& Binding : Bindings) { UAcHoltburgPresentationComponent::AddSurface(Shell, Binding.Key, Binding.Value); }
	Shell.ComponentTags.Append({TEXT("MattekarOlthoiTunnelBound"), TEXT("MattekarOlthoiTunnelTransitionBound"), Fit->Profile.Name});
	return true;
}
