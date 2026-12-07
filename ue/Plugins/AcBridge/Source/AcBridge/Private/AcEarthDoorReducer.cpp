#include "AcEarthDoorReducer.h"

#include "AcEarthTunnel.h"
#include "AcDungeonShellGeometry.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Math/Box.h"
#include "Math/Plane.h"

static constexpr double ReducerJoin = 1000.0 / 6.0;
static constexpr double ReducerHalfDoor = 500.0 / 3.0;

static FString ReducerAsset(int32 Part)
{
	return FString::Printf(TEXT("%sDoorReducer/SM_Part%d"), AcEarthTunnel::AssetRoot, Part);
}

static FString DoorwayAsset(const TCHAR* Name)
{
	return FString(AcEarthTunnel::AssetRoot) + TEXT("RectDoor/SM_") + Name;
}

static bool HasRectangularPlasterDoor(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCellPortal* Door = Cell.Portals.FindByPredicate([](const FAcEnvCellPortal& Portal)
	{
		return Portal.bHasBounds && Portal.Min.Equals(FVector(-ReducerHalfDoor / 100.0, -5, 0), .002) &&
			Portal.Max.Equals(FVector(ReducerHalfDoor / 100.0, -5, 3), .002);
	});
	const FAcEnvCell* Room = Door ? FindCell(Door->OtherCell) : nullptr;
	if (!Room) { return false; }
	FBox Bounds(EForceInit::ForceInit);
	for (const double X : {Door->Min.X, Door->Max.X})
	{
		for (const double Z : {Door->Min.Z, Door->Max.Z})
		{
			Bounds += Room->AcRot.UnrotateVector(Cell.AcPos + Cell.AcRot.RotateVector(FVector(X, -5, Z)) - Room->AcPos);
		}
	}
	const bool bPaired = Room->Portals.ContainsByPredicate([&Bounds](const FAcEnvCellPortal& Portal)
	{
		return Portal.bHasBounds && Portal.Min.Equals(Bounds.Min, .003) && Portal.Max.Equals(Bounds.Max, .003);
	});
	if (!bPaired) { return false; }
	const FVector Size = Bounds.GetSize();
	const FVector Normal = Size.X < .003 ? FVector::XAxisVector : Size.Y < .003 ? FVector::YAxisVector : FVector::ZeroVector;
	if (Normal.IsNearlyZero()) { return false; }
	bool bWall = false;
	bool bFloor = false;
	for (const FAcEnvCellPatch& Patch : Room->Patches)
	{
		const bool bDoorWall = FMath::Abs(FVector::DotProduct(Patch.Normal, Normal)) > .999 &&
			FMath::IsNearlyEqual(FVector::DotProduct(Patch.Normal, Bounds.GetCenter()), static_cast<double>(Patch.Distance), .003);
		const bool bDoorFloor = Patch.Normal.Z > .999 &&
			FMath::IsNearlyEqual(static_cast<double>(Patch.Distance), Bounds.Min.Z, .003);
		if (!bDoorWall && !bDoorFloor) { continue; }
		if (!Room->Surfaces.IsValidIndex(Patch.Slot) ||
			Room->Surfaces[Patch.Slot] != (bDoorWall ? 0x08000374u : 0x08000373u)) { return false; }
		bWall |= bDoorWall;
		bFloor |= bDoorFloor;
	}
	return bWall && bFloor;
}

static void ReducerEnvelope(int32 Part, TArray<FVector>& OutPoints)
{
	if (Part == 1 || Part == 4)
	{
		const double Side = Part == 1 ? 1.0 : -1.0;
		OutPoints = {{Side * 230.29, -ReducerJoin, 0}, {Side * 266.667, -ReducerJoin, 210},
			{Side * 230.29, -ReducerJoin, 310}, {Side * ReducerHalfDoor, ReducerJoin, 150}};
		return;
	}
	const TArray<FVector2D> Broad = {{-230.29, 0}, {-266.667, 210}, {-230.29, 310},
		{-145, 375}, {145, 375}, {230.29, 310}, {266.667, 210}, {230.29, 0}};
	const TArray<FVector2D> Middle = {{-230.29, 0}, {-230.29, 310}, {-145, 375},
		{145, 375}, {230.29, 310}, {230.29, 0}};
	const TArray<FVector2D> Door = {{-ReducerHalfDoor, 0}, {-ReducerHalfDoor, 300}, {ReducerHalfDoor, 300}, {ReducerHalfDoor, 0}};
	const TArray<FVector2D>& First = Part == 0 ? Broad : Part == 2 ? Middle : Door;
	const TArray<FVector2D>& Last = Part == 0 ? Broad : Door;
	for (const FVector2D& Point : First) { OutPoints.Emplace(Point.X, Part == 0 ? -500.0 : Part == 2 ? -ReducerJoin : ReducerJoin, Point.Y); }
	for (const FVector2D& Point : Last) { OutPoints.Emplace(Point.X, Part == 0 ? -ReducerJoin : Part == 2 ? ReducerJoin : 500.0, Point.Y); }
}

int32 AcEarthDoorReducer::Recognize(const UStaticMesh& Mesh)
{
	for (int32 Part = 0; Part < 5; ++Part)
	{
		TArray<FVector> Points;
		ReducerEnvelope(Part, Points);
		if (AcDungeonShellGeometry::Matches(Mesh, Points, [Part](const FPlane& Plane, double Area)
		{
			// End planes and the side wedges' upright portals are openings.
			if (FMath::Abs(Plane.Y) > .9999 || ((Part == 1 || Part == 4) && FMath::Abs(Plane.Z) < .0001)) { return 0.0; }
			if (Part == 2 && FMath::Abs(Plane.Z) < .0001 && FMath::Abs(Plane.X) > .9)
			{
				Area -= FMath::Sqrt(FMath::Square(2 * ReducerJoin) + FMath::Square(230.29 - ReducerHalfDoor)) * 310.0 * .5;
			}
			return Area;
		})) { return Part; }
	}
	return INDEX_NONE;
}

bool AcEarthDoorReducer::IsCandidate(const FAcEnvCell& Cell)
{
	return Cell.Tunnel.Part == 0 && Cell.Surfaces.Contains(0x08000245u) && Cell.Surfaces.Contains(0x08000246u) &&
		Cell.Surfaces.Contains(0x08000247u) && Cell.Surfaces.Contains(0x08000248u);
}

TArray<FSoftObjectPath> AcEarthDoorReducer::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (int32 Part = 0; Part < 5; ++Part) { Result.Add(AcTownDecorationAssets::ObjectPath(ReducerAsset(Part))); }
	Result.Add(AcTownDecorationAssets::ObjectPath(ReducerAsset(0) + TEXT("Earth")));
	Result.Add(AcTownDecorationAssets::ObjectPath(DoorwayAsset(TEXT("Body"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(DoorwayAsset(TEXT("Frame"))));
	return Result;
}

bool AcEarthDoorReducer::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (!IsCandidate(Cell) || !Shell.GetStaticMesh()) { return false; }
	const int32 Part = Recognize(*Shell.GetStaticMesh());
	if (Part == INDEX_NONE) { return false; }
	for (const FStaticMaterial& Material : Shell.GetStaticMesh()->GetStaticMaterials())
	{
		const int32* Slot = Slots.Find(Material.MaterialSlotName);
		if (!Slot || !Cell.Surfaces.IsValidIndex(*Slot) || Cell.Surfaces[*Slot] < 0x08000245u || Cell.Surfaces[*Slot] > 0x08000248u) { return false; }
	}
	bool bPlasterBoundary = false;
	if (Part == 0)
	{
		const FAcEnvCellPortal* Mouth = Cell.Portals.FindByPredicate([](const FAcEnvCellPortal& Portal)
		{
			return Portal.bEarthOpening && Portal.bHasBounds && Portal.Min.Equals(FVector(-2.66667, 5, 0), .02) &&
				Portal.Max.Equals(FVector(2.66667, 5, 3.75), .02);
		});
		if (!Mouth) { return false; }
		bPlasterBoundary = AcEarthTunnel::HasPlasterBoundary(Cell, *Mouth, FindCell);
		if (!bPlasterBoundary && !AcEarthTunnel::HasEarthOutletBoundary(Cell, *Mouth, FindCell)) { return false; }
	}
	const bool bRectangularDoor = Part == 3 && HasRectangularPlasterDoor(Cell, FindCell);
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(bRectangularDoor ? DoorwayAsset(TEXT("Body")) :
		ReducerAsset(Part) + (Part == 0 && !bPlasterBoundary ? TEXT("Earth") : TEXT("")));
	UStaticMesh* Collar = bPlasterBoundary ? AcTownDecorationAssets::Resolve<UStaticMesh>(
		FString(AcEarthTunnel::AssetRoot) + TEXT("PlasterTransition/SM_Collar")) : bRectangularDoor
		? AcTownDecorationAssets::Resolve<UStaticMesh>(DoorwayAsset(TEXT("Frame"))) : nullptr;
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcEarthTunnel::AssetRoot) + TEXT("M_NativeHidden"));
	if (!Mesh || !Hidden || Mesh->GetStaticMaterials().Num() != 1 || !Mesh->GetMaterial(0)) { return false; }
	if ((bPlasterBoundary || bRectangularDoor) && (!Collar || Collar->GetStaticMaterials().Num() != (bRectangularDoor ? 2 : 3) ||
		Collar->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))) { return false; }
	for (int32 Index = 0; Index < Shell.GetNumMaterials(); ++Index) { if (!Shell.GetMaterial(Index)) { return false; } }
	UStaticMeshComponent* Body = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Mesh, EAcPresentationLighting::AuthoredArchitecture);
	if (!Body) { return false; }
	Body->ComponentTags.Add(TEXT("MattekarEarthDoorReducer"));
	if (bPlasterBoundary || bRectangularDoor)
	{
		const FTransform Placement = bRectangularDoor ? FTransform(FVector(0, 500, 0)) : FTransform(FRotator(0, 180, 0), FVector(0, -500, 0));
		UStaticMeshComponent* Addition = bRectangularDoor
			? UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Collar,
				EAcPresentationLighting::AuthoredArchitecture, NAME_None, Placement)
			: AcEarthTunnel::AddPlasterCollar(Shell, *Collar, Placement);
		if (!Addition) { Body->DestroyComponent(); return false; }
		if (bRectangularDoor) { Addition->ComponentTags.Add(TEXT("MattekarEarthRectDoorBoundary")); }
	}
	for (int32 Index = 0; Index < Shell.GetNumMaterials(); ++Index) { UAcHoltburgPresentationComponent::AddSurface(Shell, Index, Hidden); }
	Shell.ComponentTags.Add(TEXT("MattekarEarthTunnelBound"));
	return true;
}
