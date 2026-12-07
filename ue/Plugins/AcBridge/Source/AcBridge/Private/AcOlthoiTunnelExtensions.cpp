#include "AcOlthoiTunnelExtensions.h"
#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiTunnelVeins.h"
#include "AcOlthoiLightOrganComponent.h"
#include "AcOlthoiWholeRoom.h"
#include "AcDungeonShellGeometry.h"
#include "AcEnvCellPatch.h"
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
struct FFit
{
	AcOlthoiTunnel::FProfile Profile;
	TArray<FVector> Points;
	int32 Quarter = INDEX_NONE;
	bool bCap = false;
	bool bArm = false;
	FTransform DonorFrame = FTransform::Identity;
};
struct FPiece
{
	FString Name;
	FTransform Frame = FTransform::Identity;
	int32 Wall = INDEX_NONE;
	bool bFloor = false;
	bool bGround = false;
};
}

static FString ExtensionAsset(const FString& Name)
{
	return FString(AcOlthoiTunnel::AssetRoot) + Name;
}

static FTransform QuarterFrame(int32 Quarter)
{
	return FTransform(FRotator(0, Quarter * 90., 0));
}

static FBox Opening(int32 Quarter, double Distance)
{
	const FVector Center = QuarterFrame(Quarter).TransformPosition(FVector(0, Distance, 187.5)) * FVector(.01, -.01, .01);
	const FVector Half = Quarter % 2 ? FVector(0, 2.6667, 1.875) : FVector(2.6667, 0, 1.875);
	return FBox(Center - Half, Center + Half);
}

static AcOlthoiTunnel::FWall MoveWall(const AcOlthoiTunnel::FWall& Source, const FTransform& Frame, double Scale = 1.)
{
	AcOlthoiTunnel::FWall Result = Source;
	Result.Length *= Scale;
	for (double& Station : Result.Stations) { Station *= Scale; }
	for (FVector& Point : Result.Ports) { Point = Frame.TransformPosition(Point); }
	for (FVector& Point : Result.Anchors) { Point = Frame.TransformPosition(Point); }
	return Result;
}

static FTransform ArmFrame(double Start)
{
	const double Scale = (500. - Start) / 198.;
	return FTransform(FQuat::Identity, FVector(0, Start - 302. * Scale, 0), FVector(1, Scale, 1));
}

static const TArray<FFit>& Fits()
{
	static const TArray<FFit> Result = []
	{
		const TArray<AcOlthoiTunnel::FProfile>& Donors = AcOlthoiTunnel::Profiles();
		const AcOlthoiTunnel::FProfile& Short = *Donors.FindByPredicate([](const AcOlthoiTunnel::FProfile& Item) { return Item.Name == TEXT("short_y"); });
		const AcOlthoiTunnel::FProfile& Junction = *Donors.FindByPredicate([](const AcOlthoiTunnel::FProfile& Item) { return Item.Name == TEXT("junction"); });
		const AcOlthoiTunnel::FProfile& Arm = Donors[0];
		const AcOlthoiTunnel::FWall& Corner = *Junction.Walls.FindByPredicate([](const AcOlthoiTunnel::FWall& Item) { return Item.Name == TEXT("left"); });
		TArray<FFit> Rows;
		FFit Crossing;
		Crossing.Profile.Name = TEXT("four_way");
		for (int32 Quarter = 0; Quarter < 4; ++Quarter)
		{
			Crossing.Profile.Openings.Add(Opening(Quarter, 433.5));
			Crossing.Profile.Walls.Add(MoveWall(Corner, QuarterFrame(Quarter)));
		}
		for (const FVector2D& Level : TArray<FVector2D>{{230, 0}, {266.667, 210}, {230.286, 310}, {145, 375}})
		{
			for (double X : {-1., 1.})
			{
				for (double Y : {-1., 1.})
				{
					Crossing.Points.Emplace(X * 433.5, Y * Level.X, Level.Y);
					Crossing.Points.Emplace(X * Level.X, Y * 433.5, Level.Y);
				}
			}
		}
		Rows.Add(MoveTemp(Crossing));
		const TArray<FVector2D> Section{{-230, 0}, {-266.667, 210}, {-230.29, 310}, {-145, 375}, {145, 375}, {230.29, 310}, {266.667, 210}, {230, 0}};
		for (int32 Quarter = 0; Quarter < 4; ++Quarter)
		{
			const FTransform Frame = QuarterFrame(Quarter);
			for (double Start : {433.5, 266.67})
			{
				FFit Mouth;
				Mouth.Quarter = Quarter;
				Mouth.bArm = Start < 300.;
				Mouth.Profile.Name = FName(*FString::Printf(TEXT("%s_mouth_%d"), Mouth.bArm ? TEXT("junction") : TEXT("crossing"), Quarter));
				Mouth.DonorFrame = Mouth.bArm ? ArmFrame(Start) * Frame : Frame;
				for (double Depth : {Start, 500.})
				{
					Mouth.Profile.Openings.Add(Opening(Quarter, Depth));
					for (const FVector2D& Point : Section)
					{
						// The longer mouth's ground ring is 0.29 cm wider on each side.
						const double X = Mouth.bArm && Point.Y == 0. ? FMath::Sign(Point.X) * 230.29 : Point.X;
						Mouth.Points.Add(Frame.TransformPosition(FVector(X, Depth, Point.Y)));
					}
				}
				for (const AcOlthoiTunnel::FWall& Wall : (Mouth.bArm ? Arm : Short).Walls)
				{
					Mouth.Profile.Walls.Add(MoveWall(Wall, Mouth.DonorFrame, Mouth.DonorFrame.GetScale3D().Y));
				}
				Rows.Add(MoveTemp(Mouth));
			}
		}
		FFit Cap;
		Cap.bCap = true;
		Cap.bArm = true;
		Cap.DonorFrame = ArmFrame(261.99);
		Cap.Profile.Name = TEXT("closed_alcove");
		Cap.Profile.Openings.Add(Opening(0, 500));
		Cap.Points.Add(FVector(0, 100, 200));
		for (double Depth : {261.99, 500.})
		{
			for (const FVector2D& Point : Section) { Cap.Points.Emplace(Point.X, Depth, Point.Y); }
		}
		for (const AcOlthoiTunnel::FWall& Wall : Arm.Walls) { Cap.Profile.Walls.Add(MoveWall(Wall, Cap.DonorFrame, Cap.DonorFrame.GetScale3D().Y)); }
		Rows.Add(MoveTemp(Cap));
		for (FFit& Fit : Rows)
		{
			const FBox Bounds(Fit.Points);
			Fit.Profile.Bounds = FBox(Bounds.Min * .01, Bounds.Max * .01);
		}
		return Rows;
	}();
	return Result;
}

static const FFit* FindFit(const FAcEnvCell& Cell)
{
	if (Cell.Patches.IsEmpty()) { return nullptr; }
	FBox ActualBounds(EForceInit::ForceInit);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const uint32 Finish = Patch.Normal.Z > .999 ? 0x08000112u : Patch.Normal.Z < -.999 ? 0x08000113u : Patch.Normal.Z > 0 ? 0x08000110u : 0x08000111u;
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Cell.Surfaces[Patch.Slot] != Finish) { return nullptr; }
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		for (const FVector2D& Coordinate : Patch.Outline)
		{
			const FVector Point = (Patch.Normal * Patch.Distance + Along * Coordinate.X + Up * Coordinate.Y) * FVector(1, -1, 1);
			if (Point.ContainsNaN()) { return nullptr; }
			ActualBounds += Point;
		}
	}
	return Fits().FindByPredicate([&Cell, &ActualBounds](const FFit& Fit)
	{
		if (Cell.Portals.Num() != Fit.Profile.Openings.Num()) { return false; }
		if (!ActualBounds.Min.Equals(Fit.Profile.Bounds.Min, .001) || !ActualBounds.Max.Equals(Fit.Profile.Bounds.Max, .001)) { return false; }
		for (const FBox& Bounds : Fit.Profile.Openings)
		{
			if (!Cell.Portals.ContainsByPredicate([&Bounds](const FAcEnvCellPortal& Portal)
				{ return Portal.bHasBounds && Portal.Min.Equals(Bounds.Min, .002) && Portal.Max.Equals(Bounds.Max, .002); })) { return false; }
		}
		return AcDungeonShellGeometry::Matches(Cell.Patches, Fit.Points, [&Fit](const FPlane& Plane, double Area)
		{
			const bool bOpening = Fit.bCap ? Plane.Y > .9999 : Fit.Quarter == INDEX_NONE ? FMath::Abs(Plane.X) > .9999 || FMath::Abs(Plane.Y) > .9999 :
				Fit.Quarter % 2 ? FMath::Abs(Plane.X) > .9999 : FMath::Abs(Plane.Y) > .9999;
			return bOpening ? 0. : Area;
		});
	});
}

const AcOlthoiTunnel::FProfile* AcOlthoiTunnelExtensions::FindProfile(const FAcEnvCell& Cell)
{
	const FFit* Fit = FindFit(Cell);
	return Fit ? &Fit->Profile : nullptr;
}

static TArray<FPiece> Pieces(const FFit& Fit)
{
	TArray<FPiece> Result;
	if (Fit.Quarter == INDEX_NONE && !Fit.bCap)
	{
		Result.Add({TEXT("SM_four_way_bed")});
		Result.Add({TEXT("SM_four_way_veins")});
		for (int32 Quarter = 0; Quarter < 4; ++Quarter)
		{
			Result.Add({TEXT("SM_junction_left"), QuarterFrame(Quarter), Quarter});
			Result.Add({TEXT("SM_junction_floor_roots_4"), QuarterFrame(Quarter), INDEX_NONE, true});
		}
		for (int32 Quarter : {0, 2}) { Result.Add({TEXT("SM_junction_floor_veins_3"), QuarterFrame(Quarter), INDEX_NONE, true}); }
		return Result;
	}
	const FString Donor = Fit.bArm ? TEXT("arm_y") : TEXT("short_y");
	const FTransform& Frame = Fit.DonorFrame;
	Result.Add({TEXT("SM_") + Donor + TEXT("_left"), Frame, 0});
	Result.Add({TEXT("SM_") + Donor + TEXT("_right"), Frame, 1});
	for (const TCHAR* Part : {TEXT("bed"), TEXT("veins")}) { Result.Add({TEXT("SM_") + Donor + TEXT("_") + Part, Frame}); }
	for (const TCHAR* Part : {TEXT("ground"), TEXT("roots"), TEXT("veins")})
	{
		Result.Add({TEXT("SM_") + Donor + TEXT("_floor_") + Part, Frame, INDEX_NONE, true, FString(Part) == TEXT("ground")});
	}
	return Result;
}

TArray<FSoftObjectPath> AcOlthoiTunnelExtensions::AssetPaths()
{
	TArray<FSoftObjectPath> Result{AcTownDecorationAssets::ObjectPath(ExtensionAsset(TEXT("M_native_ground"))),
		AcTownDecorationAssets::ObjectPath(ExtensionAsset(TEXT("M_native_ceiling")))};
	for (const FFit& Fit : Fits())
	{
		for (const FPiece& Piece : Pieces(Fit)) { Result.AddUnique(AcTownDecorationAssets::ObjectPath(ExtensionAsset(Piece.Name))); }
	}
	return Result;
}

bool AcOlthoiTunnelExtensions::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Shell.ComponentHasTag(TEXT("MattekarOlthoiTunnelBound"))) { return true; }
	const FFit* Fit = FindFit(Cell);
	UMaterialInterface* Infill = AcTownDecorationAssets::Resolve<UMaterialInterface>(ExtensionAsset(TEXT("M_infill")));
	UMaterialInterface* Ground = AcTownDecorationAssets::Resolve<UMaterialInterface>(ExtensionAsset(TEXT("M_native_ground")));
	UMaterialInterface* Ceiling = AcTownDecorationAssets::Resolve<UMaterialInterface>(ExtensionAsset(TEXT("M_native_ceiling")));
	if (!Fit || !Infill || !Ground || !Ceiling || !UAcOlthoiLightOrganComponent::AreAssetsReady()) { return false; }
	TArray<TPair<int32, UMaterialInterface*>> Bindings;
	for (const TPair<FName, int32>& Slot : Slots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot.Value)) { return false; }
		const uint32 Finish = Cell.Surfaces[Slot.Value];
		if (Finish < 0x08000110u || Finish > 0x08000113u) { continue; }
		const int32 Index = Shell.GetMaterialIndex(Slot.Key);
		if (Index == INDEX_NONE || !Shell.GetMaterial(Index)) { return false; }
		Bindings.Emplace(Index, Finish == 0x08000112 ? Ground : Finish == 0x08000113 ? Ceiling : Infill);
	}
	if (Bindings.Num() != 4) { return false; }
	const TArray<FPiece> Plan = Pieces(*Fit);
	TArray<UStaticMesh*> Meshes;
	for (const FPiece& Piece : Plan) { Meshes.Add(AcTownDecorationAssets::Resolve<UStaticMesh>(ExtensionAsset(Piece.Name))); }
	if (Meshes.Contains(nullptr)) { return false; }
	const FVector Offset = Shell.GetComponentLocation() + FVector(Shell.GetWorld()->OriginLocation) - Cell.AcPos * FVector(100, -100, 100);
	TArray<AcOlthoiTunnel::FVeinField> Fields;
	for (const AcOlthoiTunnel::FWall& Wall : Fit->Profile.Walls)
	{
		AcOlthoiTunnel::FVeinField Field;
		const double Scale = Fit->DonorFrame.GetScale3D().Y;
		if (!AcOlthoiTunnel::MakeVeinField(Cell, Wall, FVector2D(0, Wall.Length), Wall.Length / Scale, Offset, FindCell, Field)) { return false; }
		Fields.Add(MoveTemp(Field));
	}
	TArray<UStaticMeshComponent*> Added;
	for (int32 Index = 0; Index < Plan.Num(); ++Index)
	{
		const FPiece& Piece = Plan[Index];
		UStaticMeshComponent* Component = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Meshes[Index],
			Piece.bFloor ? EAcPresentationLighting::SourceProxy : EAcPresentationLighting::AuthoredArchitecture, NAME_None, Piece.Frame);
		if (!Component) { for (UStaticMeshComponent* Previous : Added) { Previous->DestroyComponent(); } return false; }
		Added.Add(Component);
		Component->ComponentTags.Append({TEXT("MattekarOlthoiTunnel"), TEXT("MattekarOlthoiTunnelExtension"), Fit->Profile.Name});
		if (Piece.bFloor) { Component->ComponentTags.Add(TEXT("MattekarOlthoiTunnelFloor")); AcUtil::OptOutOfCameraCollision(*Component); }
		if (Piece.bGround) { Component->SetCastShadow(false); }
		if (Piece.Wall != INDEX_NONE)
		{
			UMaterialInstanceDynamic* Material = Component->CreateDynamicMaterialInstance(0);
			if (!Material) { for (UStaticMeshComponent* Previous : Added) { Previous->DestroyComponent(); } return false; }
			const AcOlthoiTunnel::FVeinField& Field = Fields[Piece.Wall];
			Material->SetVectorParameterValue(TEXT("VeinBoundsA"), FLinearColor(Field.Bounds[0], Field.Bounds[1], Field.Bounds[2], Field.Bounds[3]));
			Material->SetVectorParameterValue(TEXT("VeinBoundsB"), FLinearColor(Field.Bounds[4], Field.Bounds[5], 0, 0));
			Material->SetVectorParameterValue(TEXT("VeinGesturesA"), FLinearColor(Field.Gestures[0], Field.Gestures[1], Field.Gestures[2], Field.Gestures[3]));
			Material->SetVectorParameterValue(TEXT("VeinGesturesB"), FLinearColor(Field.Gestures[4], 0, 0, 0));
		}
	}
	const bool bCrossing = Fit->Quarter == INDEX_NONE && !Fit->bCap;
	if ((bCrossing || Fit->bCap) && !UAcOlthoiLightOrganComponent::Attach(Shell, Cell, bCrossing ? FName(TEXT("four_way")) : FName(TEXT("arm_y")),
		Fit->DonorFrame))
	{
		for (UStaticMeshComponent* Previous : Added) { Previous->DestroyComponent(); }
		return false;
	}
	for (const TPair<int32, UMaterialInterface*>& Binding : Bindings) { UAcHoltburgPresentationComponent::AddSurface(Shell, Binding.Key, Binding.Value); }
	Shell.ComponentTags.Append({TEXT("MattekarOlthoiTunnelBound"), TEXT("MattekarOlthoiTunnelExtensionBound"), Fit->Profile.Name});
	AcOlthoiWholeRoom::Mark(Shell);
	return true;
}
