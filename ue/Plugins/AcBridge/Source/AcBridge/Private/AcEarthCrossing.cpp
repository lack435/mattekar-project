#include "AcEarthCrossing.h"

#include "AcDungeonShellGeometry.h"
#include "AcEarthDoorReducer.h"
#include "AcEarthTunnel.h"
#include "AcFurnishedChamberDoorComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcPrimitiveDataSlots.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static FVector CrossingTurn(const FVector& Point, int32 Quarter)
{
	switch (Quarter)
	{
	case 1: return FVector(-Point.Y, Point.X, Point.Z);
	case 2: return FVector(-Point.X, -Point.Y, Point.Z);
	case 3: return FVector(Point.Y, -Point.X, Point.Z);
	default: return Point;
	}
}

int32 AcEarthCrossing::Recognize(const UStaticMesh& Mesh)
{
	for (int32 Part = 0; Part < 5; ++Part)
	{
		TArray<FVector> Points;
		if (Part == 0)
		{
			for (const FVector2D& Level : TArray<FVector2D>{{230, 0}, {266.667, 210}, {230.286, 310}, {145, 375}})
			{
				for (const double X : {-1.0, 1.0})
				{
					for (const double Y : {-1.0, 1.0})
					{
						Points.Emplace(X * 433.5, Y * Level.X, Level.Y);
						Points.Emplace(X * Level.X, Y * 433.5, Level.Y);
					}
				}
			}
		}
		else
		{
			for (const double Y : {433.5, 500.0})
			{
				for (const FVector2D& Point : TArray<FVector2D>{{-230, 0}, {-266.667, 210}, {-230.286, 310}, {-145, 375},
					{145, 375}, {230.286, 310}, {266.667, 210}, {230, 0}})
				{
					Points.Add(CrossingTurn(FVector(Point.X, Y, Point.Y), Part - 1));
				}
			}
		}
		if (AcDungeonShellGeometry::Matches(Mesh, Points, [Part](const FPlane& Plane, double Area)
		{
			const bool bAxisX = FMath::Abs(Plane.X) > .9999;
			const bool bAxisY = FMath::Abs(Plane.Y) > .9999;
			// Four chamber openings, or the two ends of a short mouth.
			const bool bOpening = Part == 0 ? bAxisX || bAxisY : Part % 2 ? bAxisY : bAxisX;
			return bOpening ? 0.0 : Area;
		})) { return Part; }
	}
	return INDEX_NONE;
}

static FString CrossingAsset(const TCHAR* Name)
{
	return FString(AcEarthTunnel::AssetRoot) + TEXT("Crossing/SM_") + Name;
}

TArray<FSoftObjectPath> AcEarthCrossing::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(CrossingAsset(TEXT("Chamber"))),
		AcTownDecorationAssets::ObjectPath(CrossingAsset(TEXT("EarthMouth"))),
		AcTownDecorationAssets::ObjectPath(CrossingAsset(TEXT("PlasterMouth"))),
		AcTownDecorationAssets::ObjectPath(FString(AcEarthTunnel::AssetRoot) + TEXT("LowerCrossing/SM_AlcoveEarth")),
		AcTownDecorationAssets::ObjectPath(FString(AcEarthTunnel::AssetRoot) + TEXT("LowerCrossing/SM_NativeMouth"))};
}

static const FAcEnvCellPortal* CrossingPortal(const FAcEnvCell& Cell, int32 Quarter, double Distance)
{
	const FVector Mouth = CrossingTurn(FVector(0, Distance, 0), Quarter);
	const FVector Center(Mouth.X, -Mouth.Y, 1.875);
	const FVector Half = Quarter % 2 ? FVector(0, 2.66667, 1.875) : FVector(2.66667, 0, 1.875);
	return Cell.Portals.FindByPredicate([&Center, &Half](const FAcEnvCellPortal& Opening)
	{
		return Opening.bEarthOpening && Opening.bHasBounds && Opening.Min.Equals(Center - Half, .02) &&
			Opening.Max.Equals(Center + Half, .02);
	});
}

static bool CrossingSharesFrame(const FAcEnvCell& First, const FAcEnvCell& Second)
{
	return First.AcPos.Equals(Second.AcPos, .03) && First.AcRot.Equals(Second.AcRot, .001);
}

static bool CrossingHasRetainedStoneBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Room = FindCell(Portal.OtherCell);
	if (!Room || !AcEarthTunnel::HasMatchingEarthOpening(Cell, Portal, *Room)) { return false; }
	const FVector Center = Room->AcRot.UnrotateVector(Cell.AcPos + Cell.AcRot.RotateVector((Portal.Min + Portal.Max) * .5) - Room->AcPos);
	const FVector Axis = FMath::IsNearlyEqual(Portal.Min.X, Portal.Max.X, .02) ? FVector::XAxisVector : FVector::YAxisVector;
	const FVector Normal = Room->AcRot.UnrotateVector(Cell.AcRot.RotateVector(Axis));
	bool bWall = false;
	bool bFloor = false;
	for (const FAcEnvCellPatch& Patch : Room->Patches)
	{
		const bool bDoorWall = FMath::Abs(FVector::DotProduct(Patch.Normal, Normal)) > .999 &&
			FMath::IsNearlyEqual(FVector::DotProduct(Patch.Normal, Center), static_cast<double>(Patch.Distance), .003);
		const bool bDoorFloor = Patch.Normal.Z > .999 &&
			FMath::IsNearlyEqual(static_cast<double>(Patch.Distance), Center.Z - 1.875, .003);
		if (!bDoorWall && !bDoorFloor) { continue; }
		if (!Room->Surfaces.IsValidIndex(Patch.Slot) ||
			Room->Surfaces[Patch.Slot] != (bDoorWall ? 0x080000DAu : 0x080000DCu)) { return false; }
		bWall |= bDoorWall;
		bFloor |= bDoorFloor;
	}
	return bWall && bFloor;
}

static bool CrossingSupportsBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Other = FindCell(Portal.OtherCell);
	return AcEarthTunnel::HasPlasterBoundary(Cell, Portal, FindCell) ||
		AcEarthTunnel::HasEarthOutletBoundary(Cell, Portal, FindCell) ||
		AcEarthTunnel::HasEarthAlcoveBoundary(Cell, Portal, FindCell) ||
		CrossingHasRetainedStoneBoundary(Cell, Portal, FindCell) ||
		(Other && AcEarthTunnel::HasMossOpening(Cell, Portal, *Other));
}

bool AcEarthCrossing::IsSupportedLayout(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (!AcEarthDoorReducer::IsCandidate(Cell)) { return false; }
	const FAcEnvCell* Chamber = Cell.Portals.Num() == 4 ? &Cell : nullptr;
	if (!Chamber && Cell.Portals.Num() == 2)
	{
		for (int32 Quarter = 0; Quarter < 4; ++Quarter)
		{
			if (const FAcEnvCellPortal* Inner = CrossingPortal(Cell, Quarter, 4.335))
			{
				Chamber = FindCell(Inner->OtherCell);
				break;
			}
		}
	}
	if (!Chamber || !AcEarthDoorReducer::IsCandidate(*Chamber) || Chamber->Portals.Num() != 4 ||
		!CrossingSharesFrame(Cell, *Chamber)) { return false; }
	// Admit the connected five-cell layout together. An unsupported far end
	// must not leave a sculpted chamber ring against a native mouth profile.
	bool bConnected = &Cell == Chamber;
	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		const FAcEnvCellPortal* Opening = CrossingPortal(*Chamber, Quarter, 4.335);
		if (!Opening) { return false; }
		const FAcEnvCell* Mouth = FindCell(Opening->OtherCell);
		if (!Mouth || !AcEarthDoorReducer::IsCandidate(*Mouth) || Mouth->Portals.Num() != 2 ||
			!CrossingSharesFrame(*Chamber, *Mouth)) { return false; }
		bConnected |= Mouth == &Cell;
		const FAcEnvCellPortal* Inner = CrossingPortal(*Mouth, Quarter, 4.335);
		const FAcEnvCellPortal* Outer = CrossingPortal(*Mouth, Quarter, 5);
		if (!Inner || FindCell(Inner->OtherCell) != Chamber || !Outer || !CrossingSupportsBoundary(*Mouth, *Outer, FindCell)) { return false; }
	}
	return bConnected;
}

// The starter crossings already have a warm pool over the guide. Its bare
// marker also occurs at floor level and on walls in other dungeons.
static bool HasCrossingCrownLight(const FAcEnvCell& Cell)
{
	const FVector Center = Cell.AcPos + FVector(0., 0., 3.);
	return Cell.Statics.ContainsByPredicate([&Center](const FAcScenePlacement& Placement)
	{
		return Placement.ModelId == 0x02000835 && Placement.AcPos.Equals(Center, .01);
	});
}

bool AcEarthCrossing::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (!AcEarthDoorReducer::IsCandidate(Cell) || !Shell.GetStaticMesh()) { return false; }
	const int32 Part = Recognize(*Shell.GetStaticMesh());
	if (Part == INDEX_NONE || !IsSupportedLayout(Cell, FindCell)) { return false; }
	for (const FStaticMaterial& Material : Shell.GetStaticMesh()->GetStaticMaterials())
	{
		const int32* Slot = Slots.Find(Material.MaterialSlotName);
		if (!Slot || !Cell.Surfaces.IsValidIndex(*Slot) || Cell.Surfaces[*Slot] < 0x08000245u || Cell.Surfaces[*Slot] > 0x08000248u) { return false; }
	}
	bool bPlaster = false;
	bool bMoss = false;
	bool bRetainedStone = false;
	if (Part > 0)
	{
		const FVector Mouth = CrossingTurn(FVector(0, 5, 0), Part - 1);
		const FVector Center(Mouth.X, -Mouth.Y, 1.875);
		const FAcEnvCellPortal* Portal = Cell.Portals.FindByPredicate([&Center](const FAcEnvCellPortal& Opening)
		{
			return Opening.bEarthOpening && Opening.bHasBounds && ((Opening.Min + Opening.Max) * .5).Equals(Center, .02);
		});
		if (!Portal) { return false; }
		bPlaster = AcEarthTunnel::HasPlasterBoundary(Cell, *Portal, FindCell);
		bRetainedStone = CrossingHasRetainedStoneBoundary(Cell, *Portal, FindCell);
		if (const FAcEnvCell* Other = FindCell(Portal->OtherCell))
		{
			bMoss = AcEarthTunnel::HasMossOpening(Cell, *Portal, *Other);
		}
		if (!bPlaster && !bMoss && !bRetainedStone && !AcEarthTunnel::HasEarthOutletBoundary(Cell, *Portal, FindCell) &&
			!AcEarthTunnel::HasEarthAlcoveBoundary(Cell, *Portal, FindCell)) { return false; }
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(bRetainedStone
		? FString(AcEarthTunnel::AssetRoot) + TEXT("LowerCrossing/SM_NativeMouth") : CrossingAsset(Part == 0 ? TEXT("Chamber")
		: bPlaster ? TEXT("PlasterMouth") : TEXT("EarthMouth")));
	UStaticMesh* Boundary = bPlaster || bMoss ? AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcEarthTunnel::AssetRoot) +
		(bPlaster ? TEXT("PlasterTransition/SM_Collar") : TEXT("SM_MossTransition"))) : nullptr;
	// A door standing in a plaster mouth brings its own fitted surround (#4252). The mouth then takes
	// the body that meets the room's retained wall cut, in place of the collar and the body seated
	// behind it, whose crown rises above that cut and would show the room wall's back face.
	UStaticMesh* DoorMouth = bPlaster ? AcTownDecorationAssets::Resolve<UStaticMesh>(
		FString(AcEarthTunnel::AssetRoot) + TEXT("LowerCrossing/SM_NativeMouth")) : nullptr;
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcEarthTunnel::AssetRoot) + TEXT("M_NativeHidden"));
	auto Complete = [](const UStaticMesh* Candidate, int32 Materials)
	{
		return Candidate && Candidate->GetStaticMaterials().Num() == Materials &&
			!Candidate->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; });
	};
	if (!Hidden || !Complete(Mesh, 1) || ((bPlaster || bMoss) && !Complete(Boundary, bPlaster ? 3 : 1))) { return false; }
	for (int32 Index = 0; Index < Shell.GetNumMaterials(); ++Index) { if (!Shell.GetMaterial(Index)) { return false; } }
	const FRotator Rotation(0, Part > 0 ? (Part - 1) * 90.0 : 0, 0);
	UStaticMeshComponent* Body = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Mesh,
		EAcPresentationLighting::AuthoredArchitecture, NAME_None, FTransform(Rotation));
	if (!Body) { return false; }
	AcEarthTunnel::FinishBody(*Body, Shell, Cell, Slots, AcEarthTunnel::EFittedBody::Crossing);
	Body->ComponentTags.Add(TEXT("MattekarEarthCrossing"));
	if (Part == 0 && HasCrossingCrownLight(Cell))
	{
		// Run the fissure from the approach across the pool, clear of
		// the specular highlight seen at the entrance. Negative strike
		// seed selects hot rock. The existing marker supplies all the light.
		Body->SetCustomPrimitiveDataVector4(AcPrimitiveDataSlots::MineralVault, FVector4(-90., 0., 375., 0.));
		Body->SetCustomPrimitiveDataVector3(AcPrimitiveDataSlots::MineralVault + AcPrimitiveDataSlots::MineralStrikeOffset, FVector(.72, -.13, -1.6));
	}
	if (Boundary)
	{
		const FVector Position = bPlaster ? CrossingTurn(FVector(0, 500, 0), Part - 1) : FVector::ZeroVector;
		UStaticMeshComponent* Addition = bPlaster
			? AcEarthTunnel::AddPlasterCollar(Shell, *Boundary, FTransform(Rotation, Position))
			: UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Boundary,
				EAcPresentationLighting::AuthoredArchitecture, NAME_None, FTransform(Rotation, Position));
		if (!Addition) { Body->DestroyComponent(); return false; }
		if (!bPlaster) { Addition->ComponentTags.Add(TEXT("MattekarEarthMossBoundary")); }
		// Without its closed variant the doorway is not offered to a door and keeps its collar.
		UStaticMeshComponent* Closed = bPlaster && Complete(DoorMouth, 1) ? UAcHoltburgPresentationComponent::AddMesh(
			Shell, Shell, DoorMouth, EAcPresentationLighting::AuthoredArchitecture, NAME_None, FTransform(Rotation)) : nullptr;
		if (Closed)
		{
			AcEarthTunnel::FinishBody(*Closed, Shell, Cell, Slots, AcEarthTunnel::EFittedBody::Crossing);
			Closed->ComponentTags.Add(TEXT("MattekarEarthCrossing"));
			UAcHoltburgPresentationComponent::MarkDoorway(*Body, false);
			UAcHoltburgPresentationComponent::MarkDoorway(*Addition, false);
			UAcHoltburgPresentationComponent::MarkDoorway(*Closed, true);
			// A door that streamed in before this cell already stands in the mouth.
			UAcFurnishedChamberDoorComponent::GiveWayToDoor(*Addition);
		}
	}
	for (int32 Index = 0; Index < Shell.GetNumMaterials(); ++Index) { UAcHoltburgPresentationComponent::AddSurface(Shell, Index, Hidden); }
	Shell.ComponentTags.Add(TEXT("MattekarEarthTunnelBound"));
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCrossingCrownLightTest, "Mattekar.WorldStream.EarthTunnel.Junction.CrownLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCrossingCrownLightTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.AcPos = FVector(40., -20., -6.);
	FAcScenePlacement& Marker = Cell.Statics.AddDefaulted_GetRef();
	Marker.ModelId = 0x02000835;
	Marker.AcPos = Cell.AcPos;
	TestFalse(TEXT("Floor fill keeps the crown plain"), HasCrossingCrownLight(Cell));
	Marker.AcPos += FVector(1., 0., 3.);
	TestFalse(TEXT("Off-centre lights cannot claim the crown"), HasCrossingCrownLight(Cell));
	Marker.AcPos.X = Cell.AcPos.X;
	TestTrue(TEXT("Centred bare light opens the fissure"), HasCrossingCrownLight(Cell));
	Marker.ModelId = 0x02000081;
	TestFalse(TEXT("A hanging fixture supplies its own source"), HasCrossingCrownLight(Cell));
	return true;
}
#endif
