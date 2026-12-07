#include "AcOlthoiHive.h"
#include "AcOlthoiTunnel.h"
#include "AcWorldStreamerTypes.h"
#include "AcEnvCellPatch.h"
#include "AcEnvCellProfile.h"
#include "Math/Box.h"

namespace
{
struct FFitPlane
{
	uint32 Finish;
	FVector Normal;
	double Distance;
	double Area;
};
}

// Measured scalar fits for the accepted original modules, in AC metres. Actual
// install-extracted faces and finishes select them; identifiers never do (#3398).
static const TArray<FFitPlane> OlthoiCornerFit = {
	{0x080004C7,{0,-1,0},-5,7.5}, {0x080004C7,{.2248595,-.899438,-.3747658},-5.6214876,13.341664},
	{0x080004C7,{.5547002,-.8320503,0},-4.1602516,5.408327},
	{0x080004C7,{.899438,-.2248595,-.3747658},-5.6214876,13.341664},
	{0x080004C7,{.8320503,-.5547002,0},-4.1602511,5.408327}, {0x080004C7,{1,0,0},-5,7.5},
	{0x080004C6,{.3244428,-.4866643,.8111071},0,9.246621},
	{0x080004C6,{.4866643,-.3244428,.8111071},0,9.246621},
	{0x080004C6,{0,-.5144957,.8574929},0,29.154758}, {0x080004C6,{0,0,1},0,25},
	{0x080004C6,{.5144957,0,.8574929},0,29.154758}};
static const TArray<FFitPlane> OlthoiCrossFit = {
	{0x080004C6,{-.4574957,.4574957,.7624928},-2.2874784,16.393596},
	{0x080004C6,{.4574957,-.4574957,.7624928},-2.2874784,16.393596}, {0x080004C6,{0,0,1},0,75}};
static const TArray<FFitPlane> OlthoiCornerRoofFit = {
	{0x080004C9,{.5144957,0,-.8574929},-2.5724788,14.57738},
	{0x080004C9,{.6172134,-.1543033,-.7715167},-2.3145502,19.442223},
	{0x080004C9,{0,-.5144957,-.8574929},-2.5724788,14.57738},
	{0x080004C9,{.1543033,-.6172134,-.7715167},-2.3145502,19.442223}, {0x080004C9,{0,0,-1},-3,25}};
static const TArray<FFitPlane> OlthoiCrossRoofFit = {
	{0x080004C9,{-.4574957,.4574957,-.7624928},-4.5749569,16.393596},
	{0x080004C9,{.4574957,-.4574957,-.7624928},-4.5749569,16.393596}, {0x080004C9,{0,0,-1},-3,75}};
static const TArray<FFitPlane> OlthoiMouthAFit = {
	{0x080004C6,{.7432942,0,.6689647},-1.7095767,20.180436},
	{0x080004C6,{.5006652,.230306,.834442},-1.1515299,14.980069}, {0x080004C6,{0,0,1},0,30.75},
	{0x080004C6,{0,-.5144958,.8574929},0,21.408431}, {0x080004C7,{1,0,0},-5,30},
	{0x080004C7,{0,-1,0},-5,27.096398}};
static const TArray<FFitPlane> OlthoiMouthBFit = {
	{0x080004C6,{0,-.7432942,.6689647},-1.7095768,20.180436},
	{0x080004C6,{-.230306,-.5006652,.834442},-1.1515299,14.980069}, {0x080004C6,{0,0,1},0,30.75},
	{0x080004C6,{.5144958,0,.8574929},0,21.408431}, {0x080004C7,{0,-1,0},-5,30},
	{0x080004C7,{1,0,0},-5,27.096398}};
static const TArray<FFitPlane> OlthoiMouthRoofFit = {
	{0x080004C9,{0,-.5144957,-.8574929},-2.5724788,43.73214},
	{0x080004C9,{.5144957,0,-.8574929},-2.5724788,43.732139}, {0x080004C9,{0,0,-1},-3,25}};

static bool HiveFitMatches(const FAcEnvCell& Cell, const TArray<FFitPlane>& Fit)
{
	if (Cell.Patches.IsEmpty()) { return false; }
	TArray<double> Areas;
	Areas.Init(0, Fit.Num());
	FBox Bounds(EForceInit::ForceInit);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return false; }
		const int32 Index = Fit.IndexOfByPredicate([&Cell, &Patch](const FFitPlane& Plane)
		{
			return Cell.Surfaces[Patch.Slot] == Plane.Finish && Patch.Normal.Equals(Plane.Normal,.0001) &&
				FMath::IsNearlyEqual(Patch.Distance,Plane.Distance,.001);
		});
		if (Index == INDEX_NONE) { return false; }
		const FVector Along=AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up=FVector::CrossProduct(Patch.Normal,Along);
		for (const FVector2D& Coordinate : Patch.Outline)
		{
			const FVector Point=Patch.Normal*Patch.Distance+Along*Coordinate.X+Up*Coordinate.Y;
			if (Point.ContainsNaN() || Fit.ContainsByPredicate([&Point](const FFitPlane& Plane)
				{ return FVector::DotProduct(Point,Plane.Normal)<Plane.Distance-.002; })) { return false; }
			Bounds+=Point;
		}
		double Area = 0;
		for (int32 Point = 0; Point < Patch.Outline.Num(); ++Point)
		{
			Area += FVector2D::CrossProduct(Patch.Outline[Point],Patch.Outline[(Point+1)%Patch.Outline.Num()])*.5;
		}
		if (!FMath::IsFinite(Area) || Area <= 0) { return false; }
		Areas[Index] += Area;
	}
	for (int32 Index = 0; Index < Fit.Num(); ++Index)
	{
		if (!FMath::IsNearlyEqual(Areas[Index],Fit[Index].Area,.005)) { return false; }
	}
	const double Height=Fit.ContainsByPredicate([](const FFitPlane& Plane) { return Plane.Finish==0x080004C7; })?6:3;
	return Bounds.Min.Equals(FVector(-5,-5,0),.002) && Bounds.Max.Equals(FVector(5,5,Height),.002);
}

static bool HiveOpeningsMatch(const FAcEnvCell& Cell, AcOlthoiHive::EProfile Kind)
{
	using AcOlthoiHive::EProfile;
	const bool bRoof=Kind>=EProfile::CornerRoof;
	const double Height=bRoof?3:6;
	TArray<FBox> Expected={FBox(FVector(5,-5,0),FVector(5,5,Height)),
		FBox(FVector(-5,-5,0),FVector(5,-5,Height)),
		FBox(FVector(-5,-5,bRoof?0:6),FVector(5,5,bRoof?0:6))};
	if (Kind==EProfile::Cross || Kind==EProfile::CrossRoof)
	{
		Expected.Emplace(FVector(-5,-5,0),FVector(-5,5,Height));
		Expected.Emplace(FVector(-5,5,0),FVector(5,5,Height));
	}
	if (Kind==EProfile::MouthA)
	{
		Expected.Emplace(FVector(-2.33928,5,3),FVector(2.33928,5,3.75));
		Expected.Emplace(FVector(-2.6667,0,0),FVector(2.6667,5,3));
	}
	if (Kind==EProfile::MouthB)
	{
		Expected.Emplace(FVector(-5,-2.33928,3),FVector(-5,2.33928,3.75));
		Expected.Emplace(FVector(-5,-2.6667,0),FVector(0,2.6667,3));
	}
	TArray<bool> Found; Found.Init(false,Expected.Num());
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds) { return false; }
		const int32 Index=Expected.IndexOfByPredicate([&Portal](const FBox& Box)
			{ return Box.Min.Equals(Portal.Min,.002) && Box.Max.Equals(Portal.Max,.002); });
		if (Index==INDEX_NONE) { return false; }
		Found[Index]=true;
	}
	return !Found.Contains(false);
}

AcOlthoiHive::EProfile AcOlthoiHive::Profile(const FAcEnvCell& Cell)
{
	if (!Cell.Surfaces.Contains(0x080004C6) && !Cell.Surfaces.Contains(0x080004C9)) { return EProfile::None; }
	if (Cell.Portals.Num() == 1 && Cell.Surfaces.Contains(0x080004C9))
	{
		static const AcEnvCellProfile::FFace Faces[] = {{0x080004C9u, FVector(0, 0, -1), 0, 100}};
		static const FBox Opening[] = {FBox(FVector(-5, -5, 0), FVector(5, 5, 0))};
		if (AcEnvCellProfile::Matches(Cell, Faces, Opening[0], Opening))
		{
			return EProfile::FlatCrown;
		}
	}
	const TArray<FFitPlane>* Fits[] = {&OlthoiCornerFit,&OlthoiCrossFit,&OlthoiMouthAFit,&OlthoiMouthBFit,&OlthoiCornerRoofFit,&OlthoiCrossRoofFit,&OlthoiMouthRoofFit};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Fits); ++Index)
	{
		const EProfile Kind=static_cast<EProfile>(Index+1);
		if (HiveFitMatches(Cell,*Fits[Index]) && HiveOpeningsMatch(Cell,Kind)) { return Kind; }
	}
	return EProfile::None;
}

bool AcOlthoiHive::IsStyled(const FAcEnvCell& Cell)
{
	return Profile(Cell) != EProfile::None || AcOlthoiTunnel::IsStyled(Cell);
}

static FQuat HiveRotation(const FAcEnvCell& Cell)
{
	return FQuat(-Cell.AcRot.X,Cell.AcRot.Y,-Cell.AcRot.Z,Cell.AcRot.W);
}

// The same flat lid caps other interiors. Confirm the finish actually drawn in the room
// below. A portal-only cell or shared hive lining can separate the lid from the room walls.
static bool HasHiveRoomBelow(const FAcEnvCell& Cap, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Room = FindCell(Cap.Portals[0].OtherCell);
	if (!Room)
	{
		return false;
	}
	const auto HasHiveFace = [](const FAcEnvCell& Candidate)
	{
		return Candidate.Patches.ContainsByPredicate([&Candidate](const FAcEnvCellPatch& Patch)
		{
			if (!Candidate.Surfaces.IsValidIndex(Patch.Slot))
			{
				return false;
			}
			const uint32 Finish = Candidate.Surfaces[Patch.Slot];
			return Finish == 0x080004C6 || Finish == 0x080004C7 || (Finish >= 0x08000110 && Finish <= 0x08000113);
		});
	};
	if (HasHiveFace(*Room))
	{
		return true;
	}
	for (const FAcEnvCellPatch& Patch : Room->Patches)
	{
		if (!Room->Surfaces.IsValidIndex(Patch.Slot) || Room->Surfaces[Patch.Slot] != 0x080004C8)
		{
			return false;
		}
	}
	for (const FAcEnvCellPortal& Portal : Room->Portals)
	{
		const FAcEnvCell* Neighbor = FindCell(Portal.OtherCell);
		if (Neighbor && Neighbor != &Cap && HasHiveFace(*Neighbor))
		{
			return true;
		}
	}
	return false;
}

FName AcOlthoiHive::Select(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const EProfile Kind = Profile(Cell);
	if (Kind == EProfile::None) { return NAME_None; }
	if (Kind == EProfile::FlatCrown)
	{
		return HasHiveRoomBelow(Cell, FindCell) ? FlatCrown : NAME_None;
	}
	TArray<const FAcEnvCell*> Search = {&Cell};
	const FAcEnvCell* Core = nullptr;
	double Best = TNumericLimits<double>::Max();
	bool bAmbiguous = false;
	for (int32 Index = 0; Index < Search.Num() && Index < 32; ++Index)
	{
		const FAcEnvCell& Current = *Search[Index];
		if (Profile(Current) == EProfile::Cross)
		{
			const double Distance = FVector::DistSquared(Current.AcPos,Cell.AcPos);
			if (Distance < Best-.001) { Core=&Current; Best=Distance; bAmbiguous=false; }
			else if (FMath::IsNearlyEqual(Distance,Best,.001)) { bAmbiguous=true; }
		}
		for (const FAcEnvCellPortal& Portal : Current.Portals)
		{
			const FAcEnvCell* Other = FindCell(Portal.OtherCell);
			if (!Other || Search.Contains(Other) || FMath::Abs(Other->AcPos.Z-Cell.AcPos.Z)>6.01 ||
				FVector::DistSquaredXY(Other->AcPos,Cell.AcPos)>225.01 || Other->Portals.Num()==1 || !IsStyled(*Other)) { continue; }
			Search.Add(Other);
		}
	}
	if (!Core || bAmbiguous) { return NAME_None; }
	const FQuat Style = HiveRotation(*Core)*FQuat(FVector::UpVector,-UE_PI/2);
	const FVector Delta = Style.UnrotateVector((Cell.AcPos-Core->AcPos)*FVector(100,-100,100));
	const bool bRoof = Kind >= EProfile::CornerRoof;
	if (!FMath::IsNearlyEqual(Delta.Z,bRoof?600.0:0.0,.2)) { return NAME_None; }
	FString Name;
	double Yaw = 0;
	if (Kind == EProfile::Cross || Kind == EProfile::CrossRoof)
	{
		if (!FVector2D(Delta.X,Delta.Y).IsNearlyZero(.2)) { return NAME_None; }
		Name=TEXT("Cross"); Yaw=90;
	}
	else if (Kind == EProfile::Corner || Kind == EProfile::CornerRoof)
	{
		if (FMath::Abs(Delta.X)<.2 && FMath::IsNearlyEqual(FMath::Abs(Delta.Y),1000.0,.2))
		{
			Name=Delta.Y>0?TEXT("CornerA"):TEXT("CornerC"); Yaw=Delta.Y>0?-90:90;
		}
		else if (FMath::Abs(Delta.Y)<.2 && FMath::IsNearlyEqual(FMath::Abs(Delta.X),1000.0,.2))
		{
			Name=Delta.X<0?TEXT("CornerB"):TEXT("CornerD"); Yaw=Delta.X<0?-90:90;
		}
	}
	else if (FMath::IsNearlyEqual(Delta.X,-1000.0,.2) && FMath::IsNearlyEqual(Delta.Y,-1000.0,.2) &&
		(Kind == EProfile::MouthA || Kind == EProfile::MouthRoof)) { Name=TEXT("MouthA"); Yaw=0; }
	else if (FMath::IsNearlyEqual(Delta.X,1000.0,.2) && FMath::IsNearlyEqual(Delta.Y,1000.0,.2) &&
		(Kind == EProfile::MouthB || Kind == EProfile::MouthRoof)) { Name=TEXT("MouthB"); Yaw=180; }
	if (Name.IsEmpty() || (Style*FQuat(FVector::UpVector,FMath::DegreesToRadians(Yaw))).AngularDistance(HiveRotation(Cell))>.002)
	{
		return NAME_None;
	}
	return FName(*(Name+(bRoof?TEXT("Roof"):TEXT(""))));
}
