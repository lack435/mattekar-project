#include "AcOlthoiTunnelVeins.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "Misc/Crc.h"

namespace
{
struct FWallEnd
{
	const FAcEnvCell* Cell = nullptr;
	const AcOlthoiTunnel::FWall* Wall = nullptr;
	int32 End = 0;
};
struct FBrace
{
	double Distance = 0;
	FVector Position = FVector::ZeroVector;
};
}

static FVector TunnelPoint(const FAcEnvCell& Cell, const FVector& Point)
{
	return (Cell.AcPos + Cell.AcRot.RotateVector(Point * FVector(.01, -.01, .01))) * FVector(100, -100, 100);
}

static FWallEnd ConnectedEnd(const FWallEnd& End, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FVector Port = TunnelPoint(*End.Cell, End.Wall->Ports[End.End]);
	FWallEnd Result;
	TSet<const FAcEnvCell*> Visited;
	for (const FAcEnvCellPortal& Portal : End.Cell->Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other || Other == End.Cell || Visited.Contains(Other))
		{
			continue;
		}
		Visited.Add(Other);
		const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(*Other);
		if (!Profile)
		{
			continue;
		}
		for (const AcOlthoiTunnel::FWall& Wall : Profile->Walls)
		{
			for (int32 Side = 0; Side < 2; ++Side)
			{
				if (Port.Equals(TunnelPoint(*Other, Wall.Ports[Side]), .2))
				{
					if (Result.Cell)
					{
						return {}; // Ambiguous adjacency leaves a bounded partial bay.
					}
					Result = {Other, &Wall, Side};
				}
			}
		}
	}
	return Result;
}

static FBrace ExtendedBrace(const FWallEnd& End)
{
	const FVector First = TunnelPoint(*End.Cell, End.Wall->Ports[1 - End.End]);
	const FVector Last = TunnelPoint(*End.Cell, End.Wall->Ports[End.End]);
	return {100, Last + (Last - First).GetSafeNormal() * 100};
}

static bool NearestBrace(const FWallEnd& End, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TSet<const AcOlthoiTunnel::FWall*> VisitedWalls, TSet<const FAcEnvCell*> VisitedCells, FBrace& OutBrace)
{
	if (VisitedCells.Num() > 32 || (VisitedCells.Contains(End.Cell) && VisitedWalls.Contains(End.Wall)))
	{
		return false;
	}
	VisitedCells.Add(End.Cell);
	VisitedWalls.Add(End.Wall);
	if (!End.Wall->Stations.IsEmpty())
	{
		const int32 Index = End.End == 0 ? 0 : End.Wall->Stations.Num() - 1;
		OutBrace.Distance = End.End == 0 ? End.Wall->Stations[Index] : End.Wall->Length - End.Wall->Stations[Index];
		OutBrace.Position = TunnelPoint(*End.Cell, End.Wall->Anchors[Index]);
		return true;
	}
	const FWallEnd Across{End.Cell, End.Wall, 1 - End.End};
	const FWallEnd Next = ConnectedEnd(Across, FindCell);
	if (Next.Cell)
	{
		if (!NearestBrace(Next, FindCell, MoveTemp(VisitedWalls), MoveTemp(VisitedCells), OutBrace))
		{
			return false;
		}
	}
	else
	{
		OutBrace = ExtendedBrace(Across);
	}
	OutBrace.Distance += End.Wall->Length;
	return true;
}

static bool Before(const FVector& First, const FVector& Second)
{
	return First.X != Second.X ? First.X < Second.X : First.Y != Second.Y ? First.Y < Second.Y : First.Z < Second.Z;
}

static float Gesture(const FVector& First, const FVector& Second)
{
	const bool bForward = Before(First, Second);
	const FVector& Low = bForward ? First : Second;
	const FVector& High = bForward ? Second : First;
	const FString Key = FString::Printf(TEXT("%.0f,%.0f,%.0f,%.0f,%.0f,%.0f"),
		Low.X / 10, Low.Y / 10, Low.Z / 10, High.X / 10, High.Y / 10, High.Z / 10);
	const FTCHARToUTF8 Bytes(*Key);
	return (1 + FCrc::MemCrc32(Bytes.Get(), Bytes.Length()) % 3) * (bForward ? 1.0f : -1.0f);
}

bool AcOlthoiTunnel::MakeVeinField(const FAcEnvCell& Cell, const FWall& Wall, const FVector2D& Range, double MeshLength, const FVector& AbsoluteOffset,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FVeinField& OutField)
{
	OutField = {};
	if (Range.X < 0 || Range.Y > Wall.Length || Range.Y <= Range.X || MeshLength <= 0 ||
		Range.ContainsNaN() || !FMath::IsFinite(MeshLength))
	{
		return false;
	}
	TArray<FBrace> Outside;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FWallEnd End{&Cell, &Wall, Side};
		const FWallEnd Next = ConnectedEnd(End, FindCell);
		FBrace Brace;
		if (Next.Cell)
		{
			if (!NearestBrace(Next, FindCell, {&Wall}, {&Cell}, Brace))
			{
				return false;
			}
		}
		else
		{
			Brace = ExtendedBrace(End);
		}
		Outside.Add(Brace);
	}
	OutField.Bounds.Add(-Outside[0].Distance);
	OutField.Bounds.Append(Wall.Stations);
	OutField.Bounds.Add(Wall.Length + Outside[1].Distance);
	TArray<FVector> Anchors{Outside[0].Position};
	for (const FVector& Point : Wall.Anchors)
	{
		Anchors.Add(TunnelPoint(Cell, Point));
	}
	Anchors.Add(Outside[1].Position);
	for (int32 Index = 0; Index + 1 < Anchors.Num(); ++Index)
	{
		OutField.Gestures.Add(Gesture(Anchors[Index] + AbsoluteOffset, Anchors[Index + 1] + AbsoluteOffset));
	}
	// A repeated saved bay keeps only the bracketing braces and its own stations.
	// Convert their full-wall distances back into that mesh's original metric UVs.
	int32 First = 0;
	while (First + 1 < OutField.Bounds.Num() && OutField.Bounds[First + 1] <= Range.X)
	{
		++First;
	}
	int32 LastBoundary = First + 1;
	while (LastBoundary < OutField.Bounds.Num() - 1 && OutField.Bounds[LastBoundary] < Range.Y)
	{
		++LastBoundary;
	}
	OutField.Bounds = TArray<double>(OutField.Bounds.GetData() + First, LastBoundary - First + 1);
	OutField.Gestures = TArray<float>(OutField.Gestures.GetData() + First, LastBoundary - First);
	for (double& Bound : OutField.Bounds)
	{
		Bound = (Bound - Range.X) * MeshLength / (Range.Y - Range.X);
	}
	if (OutField.Bounds.Num() > 6 || OutField.Gestures.Num() > 5)
	{
		return false;
	}
	const double Last = OutField.Bounds.Last();
	for (int32 Index = 1; OutField.Bounds.Num() < 6; ++Index)
	{
		OutField.Bounds.Add(Last + Index * 1000);
	}
	while (OutField.Gestures.Num() < 5)
	{
		OutField.Gestures.Add(1);
	}
	return true;
}
