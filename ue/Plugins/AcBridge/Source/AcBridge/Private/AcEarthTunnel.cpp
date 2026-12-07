#include "AcEarthTunnel.h"
#include "AcEarthDoorReducer.h"
#include "AcEarthCrossing.h"
#include "AcDungeonShellGeometry.h"

#include "AcFurnishedChamber.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Math/Box.h"
#include "Math/Plane.h"
#include "StaticMeshResources.h"
#include "Util/AcMeshCollision.h"

static const TCHAR* EarthPieces[] = {TEXT("SM_Bend"), TEXT("SM_Inlet"), TEXT("SM_Outlet"), TEXT("SM_Straight")};

static FString EarthAsset(const TCHAR* Name)
{
	return FString(AcEarthTunnel::AssetRoot) + Name;
}

static FString PlasterAsset(const TCHAR* Name)
{
	return EarthAsset(TEXT("PlasterTransition/")) + Name;
}

static FBox OpeningBounds(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal)
{
	FBox Bounds(EForceInit::ForceInit);
	for (double X : {Portal.Min.X, Portal.Max.X})
	{
		for (double Y : {Portal.Min.Y, Portal.Max.Y})
		{
			for (double Z : {Portal.Min.Z, Portal.Max.Z})
			{
				Bounds += Cell.AcRot.RotateVector(FVector(X, Y, Z)) + Cell.AcPos;
			}
		}
	}
	return Bounds;
}

static bool HasMatchingOpening(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	const FAcEnvCell& Other, bool bOutletEnd = false)
{
	const FBox Bounds = OpeningBounds(Cell, Portal);
	const FVector LocalNormal = FMath::IsNearlyEqual(Portal.Min.X, Portal.Max.X, .02)
		? FVector::XAxisVector : FVector::YAxisVector;
	const FVector Normal = Cell.AcRot.RotateVector(LocalNormal);
	return Other.Portals.ContainsByPredicate([&Other, &Bounds, &Normal, bOutletEnd](const FAcEnvCellPortal& Opening)
	{
		if (!Opening.bEarthOpening || !Opening.bHasBounds) { return false; }
		if (bOutletEnd && (!FMath::IsNearlyEqual(Opening.Min.Y, -5.0, .02) ||
			!FMath::IsNearlyEqual(Opening.Max.Y, -5.0, .02))) { return false; }
		FVector LocalNormal = FVector::ZeroVector;
		if (FMath::IsNearlyEqual(Opening.Min.X, Opening.Max.X, .02))
		{
			LocalNormal = FVector::XAxisVector;
		}
		else if (FMath::IsNearlyEqual(Opening.Min.Y, Opening.Max.Y, .02))
		{
			LocalNormal = FVector::YAxisVector;
		}
		if (FMath::Abs(FVector::DotProduct(Normal, Other.AcRot.RotateVector(LocalNormal))) < .999) { return false; }
		const FBox OtherBounds = OpeningBounds(Other, Opening);
		return Bounds.Min.Equals(OtherBounds.Min, .03) && Bounds.Max.Equals(OtherBounds.Max, .03);
	});
}

bool AcEarthTunnel::HasMatchingEarthOpening(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal, const FAcEnvCell& Other)
{
	return HasMatchingOpening(Cell, Portal, Other);
}

bool AcEarthTunnel::HasPlasterBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Other = FindCell(Portal.OtherCell);
	return Other && AcFurnishedChamber::IsPlasterRoom(Other->Surfaces) && HasMatchingEarthOpening(Cell, Portal, *Other);
}

bool AcEarthTunnel::HasEarthOutletBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Other = FindCell(Portal.OtherCell);
	return Other && Other->Tunnel.Part == 3 && IsStyled(*Other) && HasMatchingOpening(Cell, Portal, *Other, true);
}

static bool HasClosedAlcovePatches(const FAcEnvCell& Cell)
{
	if (!AcEarthTunnel::IsStyled(Cell) || Cell.Tunnel.Part != 0 || Cell.Portals.Num() != 1) { return false; }
	const FAcEnvCellPortal& Portal = Cell.Portals[0];
	if (!Portal.bEarthOpening || !Portal.bHasBounds || !Portal.Min.Equals(FVector(-2.66667, -5, 0), .02) ||
		!Portal.Max.Equals(FVector(2.66667, -5, 3.75), .02)) { return false; }
	TArray<uint32> Finishes;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot)) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		if (Finish < 0x08000245u || Finish > 0x08000248u) { return false; }
		Finishes.AddUnique(Finish);
	}
	if (Finishes.Num() != 4) { return false; }
	TArray<FVector> Points = {FVector(0, 100, 200)};
	for (const double Y : {261.99, 500.0})
	{
		for (const FVector2D& Point : TArray<FVector2D>{{-230, 0}, {-266.667, 210}, {-230.29, 310}, {-145, 375},
			{145, 375}, {230.29, 310}, {266.667, 210}, {230, 0}})
		{
			Points.Emplace(Point.X, Y, Point.Y);
		}
	}
	return AcDungeonShellGeometry::Matches(Cell.Patches, Points, [](const FPlane& Plane, double Area)
	{
		return Plane.Y > .9999 ? 0.0 : Area;
	});
}

bool AcEarthTunnel::HasEarthAlcoveBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Other = FindCell(Portal.OtherCell);
	return Other && HasClosedAlcovePatches(*Other) && FindCell(Other->Portals[0].OtherCell) == &Cell &&
		HasMatchingEarthOpening(Cell, Portal, *Other);
}

static bool IsPlasterPassage(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	// The accepted kit fits a straight connector with plaster rooms at both
	// ends. A one-ended return needs its own untrimmed opposite body boundary.
	if (Cell.Tunnel.Part != 4 || Cell.Portals.Num() != 2)
	{
		return false;
	}
	uint8 Ends = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bEarthOpening || !Portal.bHasBounds || !FMath::IsNearlyEqual(Portal.Min.Y, Portal.Max.Y, .02))
		{
			return false;
		}
		const uint8 End = FMath::IsNearlyEqual(Portal.Min.Y, -5.0, .02) ? 1
			: FMath::IsNearlyEqual(Portal.Min.Y, 5.0, .02) ? 2 : 0;
		if (!End || (Ends & End) || !AcEarthTunnel::HasPlasterBoundary(Cell, Portal, FindCell))
		{
			return false;
		}
		Ends |= End;
	}
	return Ends == 3;
}

static bool HasClosedAlcoveGeometry(const UStaticMesh& Mesh)
{
	// Classify the already-decoded, small native shell once on attachment. This
	// needs no new extraction pass, sidecar field or shape-id registry. A bounds
	// match alone would hide internal geometry or fill an unsupported back opening.
	const FStaticMeshRenderData* Data = Mesh.GetRenderData();
	if (!Mesh.bAllowCPUAccess || !Data || Data->LODResources.IsEmpty()) { return false; }
	const FBox Bounds = Mesh.GetBoundingBox();
	if (!Bounds.Min.Equals(FVector(-266.667, 100, 0), .1) ||
		!Bounds.Max.Equals(FVector(266.667, 500, 375), .1)) { return false; }
	const FStaticMeshLODResources& Lod = Data->LODResources[0];
	const FPositionVertexBuffer& Positions = Lod.VertexBuffers.PositionVertexBuffer;
	if (!Positions.GetVertexData()) { return false; }
	const FVector2D Profile[] = {{-230, 0}, {-266.667, 210}, {-230.29, 310}, {-145, 375},
		{145, 375}, {230.29, 310}, {266.667, 210}, {230, 0}};
	TArray<FPlane> Planes;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const FVector2D& First = Profile[Index];
		const FVector2D& Second = Profile[(Index + 1) % 8];
		const FVector BackFirst(First.X, 261.99, First.Y);
		const FVector BackSecond(Second.X, 261.99, Second.Y);
		Planes.Emplace(BackFirst, BackSecond, FVector(First.X, 500, First.Y));
		Planes.Emplace(BackFirst, BackSecond, FVector(0, 100, 200));
	}
	for (FPlane& Plane : Planes)
	{
		if (Plane.PlaneDot(FVector(0, 400, 200)) < 0) { Plane = Plane.Flip(); }
	}
	for (uint32 Index = 0; Index < Positions.GetNumVertices(); ++Index)
	{
		const FVector3f& Point = Positions.VertexPosition(Index);
		if (Point.ContainsNaN() || Point.Y > 500.1f || Planes.ContainsByPredicate([&Point](const FPlane& Plane)
			{ return Plane.PlaneDot(FVector(Point)) < -.1; }))
		{
			return false;
		}
	}
	TArray<uint32> Indices;
	Lod.IndexBuffer.GetCopy(Indices);
	if (Indices.IsEmpty() || Indices.Num() % 3) { return false; }
	double BackArea = 0;
	for (int32 Index = 0; Index < Indices.Num(); Index += 3)
	{
		if (Indices[Index] >= Positions.GetNumVertices() || Indices[Index + 1] >= Positions.GetNumVertices() ||
			Indices[Index + 2] >= Positions.GetNumVertices()) { return false; }
		const FVector3f& First = Positions.VertexPosition(Indices[Index]);
		const FVector3f& Second = Positions.VertexPosition(Indices[Index + 1]);
		const FVector3f& Third = Positions.VertexPosition(Indices[Index + 2]);
		bool bBoundaryFace = false;
		for (int32 PlaneIndex = 0; PlaneIndex < Planes.Num(); ++PlaneIndex)
		{
			const FPlane& Plane = Planes[PlaneIndex];
			if (FMath::Abs(Plane.PlaneDot(FVector(First))) <= .1 &&
				FMath::Abs(Plane.PlaneDot(FVector(Second))) <= .1 &&
				FMath::Abs(Plane.PlaneDot(FVector(Third))) <= .1)
			{
				bBoundaryFace = true;
				if (PlaneIndex % 2)
				{
					// Only inward-facing cap area; two-sided drawing must not
					// double the coverage of this tapered closed end.
					BackArea += FMath::Max(0.f, FVector3f::CrossProduct(Third - First, Second - First).Y) * .5;
				}
				break;
			}
		}
		if (!bBoundaryFace) { return false; }
	}
	return FMath::IsNearlyEqual(BackArea, 178389.6, 400.0);
}

static bool HasAlcoveShell(const UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots)
{
	if (Cell.Tunnel.Part != 0 || Cell.Portals.Num() != 1 || !Shell.GetStaticMesh()) { return false; }
	const FAcEnvCellPortal& Portal = Cell.Portals[0];
	// Portal bounds are in AC's frame: its -Y mouth is +Y on the UE mesh.
	if (!Portal.bEarthOpening || !Portal.bHasBounds ||
		!Portal.Min.Equals(FVector(-2.66667, -5, 0), .02) ||
		!Portal.Max.Equals(FVector(2.66667, -5, 3.75), .02)) { return false; }
	TArray<uint32> Finishes;
	for (const FStaticMaterial& Material : Shell.GetStaticMesh()->GetStaticMaterials())
	{
		const int32* Slot = Slots.Find(Material.MaterialSlotName);
		if (!Slot || !Cell.Surfaces.IsValidIndex(*Slot)) { return false; }
		const uint32 Surface = Cell.Surfaces[*Slot];
		if (Surface < 0x08000245u || Surface > 0x08000248u) { return false; }
		Finishes.AddUnique(Surface);
	}
	return Finishes.Num() == 4 && HasClosedAlcoveGeometry(*Shell.GetStaticMesh());
}

static bool IsEarthAlcove(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (!HasClosedAlcovePatches(Cell)) { return false; }
	const FAcEnvCellPortal& Portal = Cell.Portals[0];
	const FAcEnvCell* Other = FindCell(Portal.OtherCell);
	return Other && Other->Portals.Num() == 2 && AcEarthTunnel::HasMatchingEarthOpening(Cell, Portal, *Other) &&
		AcEarthCrossing::IsSupportedLayout(*Other, FindCell);
}

bool AcEarthTunnel::IsStyled(const FAcEnvCell& Cell)
{
	if (AcEarthDoorReducer::IsCandidate(Cell)) { return true; }
	if (Cell.Tunnel.Part == 0 && Cell.Portals.Num() == 1)
	{
		const FAcEnvCellPortal& Portal = Cell.Portals[0];
		return Portal.bEarthOpening && Portal.bHasBounds &&
			Portal.Min.Equals(FVector(-2.66667, -5, 0), .02) && Portal.Max.Equals(FVector(2.66667, -5, 3.75), .02) &&
			Cell.Surfaces.Contains(0x08000245u) && Cell.Surfaces.Contains(0x08000246u) &&
			Cell.Surfaces.Contains(0x08000247u) && Cell.Surfaces.Contains(0x08000248u);
	}
	if (Cell.Tunnel.Part < 1 || Cell.Tunnel.Part > 4 || Cell.Tunnel.MaskSlots.IsEmpty()) { return false; }
	TArray<uint32> Finishes;
	for (uint16 Slot : Cell.Tunnel.MaskSlots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot)) { return false; }
		const uint32 Surface = Cell.Surfaces[Slot];
		if (Surface < 0x08000245u || Surface > 0x08000248u) { return false; }
		Finishes.AddUnique(Surface);
	}
	return Finishes.Num() == 4;
}

bool AcEarthTunnel::HasMossBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal, const FAcEnvCell& Other)
{
	// Only the accepted straight outlet end. Other mouths need their own style
	// frames/UV phases; guessing would reintroduce a visible join or block a bend.
	if (!IsStyled(Cell) || Cell.Tunnel.Part != 3 || !Portal.bEarthOpening || !Portal.bHasBounds ||
		!FMath::IsNearlyEqual(Portal.Min.Y, -5.0, .02) || !FMath::IsNearlyEqual(Portal.Max.Y, -5.0, .02) ||
		!Other.Surfaces.Contains(0x08000526u) || !Other.Surfaces.Contains(0x080002ACu)) { return false; }
	const FVector Center = (Portal.Min + Portal.Max) * .5;
	const FVector WorldCenter = Cell.AcRot.RotateVector(Center) + Cell.AcPos;
	return Other.Portals.ContainsByPredicate([&Other, &WorldCenter](const FAcEnvCellPortal& Opening)
	{
		return Opening.bEarthOpening && Opening.bHasBounds &&
			(Other.AcRot.RotateVector((Opening.Min + Opening.Max) * .5) + Other.AcPos).Equals(WorldCenter, .03);
	});
}

bool AcEarthTunnel::HasMossOpening(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal, const FAcEnvCell& Other)
{
	return Portal.bEarthOpening && Portal.bHasBounds && Other.Surfaces.Contains(0x08000526u) &&
		Other.Surfaces.Contains(0x080002ACu) && HasMatchingEarthOpening(Cell, Portal, Other);
}

TArray<FSoftObjectPath> AcEarthTunnel::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : EarthPieces) { Result.Add(AcTownDecorationAssets::ObjectPath(EarthAsset(Name))); }
	Result.Add(AcTownDecorationAssets::ObjectPath(EarthAsset(TEXT("SM_MossTransition"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(EarthAsset(TEXT("M_NativeHidden"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(PlasterAsset(TEXT("SM_Straight"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(PlasterAsset(TEXT("SM_Collar"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(PlasterAsset(TEXT("SM_Alcove"))));
	Result.Append(AcEarthDoorReducer::AssetPaths());
	Result.Append(AcEarthCrossing::AssetPaths());
	return Result;
}

UStaticMeshComponent* AcEarthTunnel::AddPlasterCollar(UStaticMeshComponent& Shell, UStaticMesh& Collar,
	const FTransform& Placement)
{
	UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, &Collar,
		EAcPresentationLighting::AuthoredArchitecture, NAME_None, Placement);
	if (!Addition)
	{
		return nullptr;
	}
	Addition->ComponentTags.Add(TEXT("MattekarEarthPlasterBoundary"));
	return Addition;
}

bool AcEarthTunnel::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Shell.ComponentHasTag(TEXT("MattekarEarthTunnelBound"))) { return false; }
	if (AcEarthDoorReducer::Attach(Shell, Cell, Slots, FindCell)) { return true; }
	if (AcEarthCrossing::Attach(Shell, Cell, Slots, FindCell)) { return true; }
	const bool bAlcoveShell = HasAlcoveShell(Shell, Cell, Slots);
	const bool bPlasterAlcove = bAlcoveShell && HasPlasterBoundary(Cell, Cell.Portals[0], FindCell);
	const bool bEarthAlcove = bAlcoveShell && IsEarthAlcove(Cell, FindCell);
	const bool bAlcove = bPlasterAlcove || bEarthAlcove;
	if (!bAlcove && (Cell.Tunnel.Part == 0 || !IsStyled(Cell))) { return false; }
	const bool bPlasterPassage = IsPlasterPassage(Cell, FindCell);
	const bool bStoneBoundary = bPlasterAlcove || bPlasterPassage;
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(bEarthAlcove ? EarthAsset(TEXT("LowerCrossing/SM_AlcoveEarth")) : bPlasterAlcove ? PlasterAsset(TEXT("SM_Alcove")) : bPlasterPassage
		? PlasterAsset(TEXT("SM_Straight")) : EarthAsset(EarthPieces[Cell.Tunnel.Part - 1]));
	UStaticMesh* Collar = bStoneBoundary ? AcTownDecorationAssets::Resolve<UStaticMesh>(PlasterAsset(TEXT("SM_Collar"))) : nullptr;
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(EarthAsset(TEXT("M_NativeHidden")));
	UStaticMesh* Transition = nullptr;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (const FAcEnvCell* Other = FindCell(Portal.OtherCell); Other && HasMossBoundary(Cell, Portal, *Other))
		{
			Transition = AcTownDecorationAssets::Resolve<UStaticMesh>(EarthAsset(TEXT("SM_MossTransition")));
			if (!Transition) { return false; }
		}
	}
	auto Complete = [](const UStaticMesh* Candidate)
	{
		return Candidate && Candidate->GetStaticMaterials().Num() == 1 && Candidate->GetStaticMaterials()[0].MaterialInterface;
	};
	if (!Complete(Mesh) || !Hidden || (Transition && !Complete(Transition))) { return false; }
	if (bStoneBoundary && (!Collar || Collar->GetStaticMaterials().Num() != 3 ||
		Collar->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })))
	{
		return false;
	}
	TArray<int32> MaskMaterials;
	if (bAlcove)
	{
		for (int32 Index = 0; Index < Shell.GetNumMaterials(); ++Index)
		{
			if (!Shell.GetMaterial(Index)) { return false; }
			MaskMaterials.Add(Index);
		}
	}
	for (uint16 Mask : Cell.Tunnel.MaskSlots)
	{
		bool bFound = false;
		for (const TPair<FName, int32>& Slot : Slots)
		{
			if (Slot.Value != Mask) { continue; }
			const int32 Index = Shell.GetMaterialIndex(Slot.Key);
			if (Index == INDEX_NONE || !Shell.GetMaterial(Index)) { return false; }
			MaskMaterials.AddUnique(Index); bFound = true;
		}
		if (!bFound) { return false; }
	}
	UStaticMeshComponent* Body = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Mesh, EAcPresentationLighting::AuthoredArchitecture);
	if (!Body) { return false; }
	if (!bEarthAlcove) { AcUtil::OptOutOfCameraCollision(*Body); }
	Body->ComponentTags.Add(TEXT("MattekarEarthTunnel"));
	if (bAlcove) { Body->ComponentTags.Add(TEXT("MattekarEarthAlcove")); }
	if (bStoneBoundary)
	{
		TArray<UStaticMeshComponent*> Collars;
		TArray<double> Ends;
		if (!bAlcove) { Ends.Add(-1.0); }
		Ends.Add(1.0);
		for (const double End : Ends)
		{
			const FTransform Placement(FRotator(0.0, End > 0.0 ? 0.0 : 180.0, 0.0), FVector(0.0, End * 500.0, 0.0));
			UStaticMeshComponent* Addition = AddPlasterCollar(Shell, *Collar, Placement);
			if (!Addition)
			{
				for (UStaticMeshComponent* Created : Collars)
				{
					Created->DestroyComponent();
				}
				Body->DestroyComponent();
				return false;
			}
			AcUtil::OptOutOfCameraCollision(*Addition);
			Collars.Add(Addition);
		}
	}
	if (Transition)
	{
		UStaticMeshComponent* Lip = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Transition, EAcPresentationLighting::AuthoredArchitecture);
		if (!Lip) { Body->DestroyComponent(); return false; }
		AcUtil::OptOutOfCameraCollision(*Lip);
		Lip->ComponentTags.Add(TEXT("MattekarEarthMossBoundary"));
	}
	for (int32 Index : MaskMaterials) { UAcHoltburgPresentationComponent::AddSurface(Shell, Index, Hidden); }
	Shell.ComponentTags.Add(TEXT("MattekarEarthTunnelBound"));
	return true;
}
