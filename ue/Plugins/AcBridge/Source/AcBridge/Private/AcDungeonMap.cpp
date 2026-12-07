#include "AcDungeonMap.h"

#include "AcEnvCellPatch.h"

static bool IsEnclosedCell(const FAcEnvCell& Cell)
{
	bool bSeenOutside = false;
	// An unclassified cell (no EnvCellFlags in its source) counts as enclosed: it suppresses the
	// overworld as an enclosed cell does (FAcInteriorClassification).
	Cell.TryGetSeenOutside(bSeenOutside);
	return !bSeenOutside;
}

TSet<uint16> AcDungeonMap::FindEnclosedArea(uint32 Landblock, const TMap<uint32, FAcEnvCell>& Cells, uint16 Start)
{
	TSet<uint16> Found;
	TArray<uint16> Pending;
	Pending.Add(Start);
	while (!Pending.IsEmpty())
	{
		const uint16 Index = Pending.Pop(EAllowShrinking::No);
		if (Index == OutsideCell || Found.Contains(Index))
		{
			continue;
		}
		const FAcEnvCell* Cell = Cells.Find((Landblock << 16) | Index);
		if (!Cell || !IsEnclosedCell(*Cell))
		{
			continue;
		}
		Found.Add(Index);
		for (const FAcEnvCellPortal& Portal : Cell->Portals)
		{
			Pending.Add(Portal.OtherCell);
		}
	}
	return Found;
}

static void AddCellFaces(uint16 Index, const FAcEnvCell& Cell, FAcDungeonMapArea& OutArea)
{
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Outline.Num() < 2)
		{
			continue;
		}
		const FVector Normal = Cell.AcRot.RotateVector(Patch.Normal);
		const bool bFloor = Normal.Z >= AcDungeonMap::FloorNormalZ;
		const bool bWall = FMath::Abs(Normal.Z) < AcDungeonMap::WallNormalZ;
		if (!bFloor && !bWall)
		{
			continue;
		}
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		TArray<FVector> Points;
		Points.Reserve(Patch.Outline.Num());
		float MinZ = TNumericLimits<float>::Max();
		float MaxZ = TNumericLimits<float>::Lowest();
		for (const FVector2D& Point : Patch.Outline)
		{
			const FVector Local = Patch.Normal * Patch.Distance + Along * Point.X + Up * Point.Y;
			const FVector Block = Cell.AcPos + Cell.AcRot.RotateVector(Local);
			Points.Add(Block);
			MinZ = FMath::Min(MinZ, static_cast<float>(Block.Z));
			MaxZ = FMath::Max(MaxZ, static_cast<float>(Block.Z));
		}
		if (bFloor)
		{
			if (Points.Num() < 3)
			{
				continue;
			}
			FAcDungeonMapFloor& Floor = OutArea.Floors.AddDefaulted_GetRef();
			Floor.Points.Reserve(Points.Num());
			for (const FVector& Point : Points)
			{
				const FVector2f Flat(static_cast<float>(Point.X), static_cast<float>(Point.Y));
				Floor.Points.Add(Flat);
				OutArea.Bounds += Flat;
			}
			Floor.MinZ = MinZ;
			Floor.MaxZ = MaxZ;
			Floor.Cell = Index;
			Floor.bSloped = Normal.Z < AcDungeonMap::LevelNormalZ;
			if (Floor.bSloped)
			{
				int32 TopCount = 0;
				for (const FVector& Point : Points)
				{
					if (Point.Z >= MaxZ - 0.15f)
					{
						Floor.Top += FVector2f(static_cast<float>(Point.X), static_cast<float>(Point.Y));
						++TopCount;
					}
				}
				Floor.Top /= static_cast<float>(FMath::Max(TopCount, 1));
			}
			continue;
		}
		// A wall seen from above is the segment its face stands on: the face's points spread along
		// the horizontal tangent, at the face's distance along its horizontal normal.
		const FVector2f Across = FVector2f(static_cast<float>(Normal.X), static_cast<float>(Normal.Y)).GetSafeNormal();
		if (Across.IsNearlyZero())
		{
			continue;
		}
		const FVector2f Tangent(-Across.Y, Across.X);
		float MinAlong = TNumericLimits<float>::Max();
		float MaxAlong = TNumericLimits<float>::Lowest();
		float Offset = 0.0f;
		for (const FVector& Point : Points)
		{
			const FVector2f Flat(static_cast<float>(Point.X), static_cast<float>(Point.Y));
			MinAlong = FMath::Min(MinAlong, FVector2f::DotProduct(Flat, Tangent));
			MaxAlong = FMath::Max(MaxAlong, FVector2f::DotProduct(Flat, Tangent));
			Offset += FVector2f::DotProduct(Flat, Across);
		}
		if (MaxAlong - MinAlong < 0.05f)
		{
			continue; // a face seen edge-on from above with no length: nothing to draw
		}
		Offset /= static_cast<float>(Points.Num());
		FAcDungeonMapWall& Wall = OutArea.Walls.AddDefaulted_GetRef();
		Wall.A = Across * Offset + Tangent * MinAlong;
		Wall.B = Across * Offset + Tangent * MaxAlong;
		Wall.MinZ = MinZ;
		Wall.MaxZ = MaxZ;
		Wall.Cell = Index;
	}
}

FAcDungeonMapArea AcDungeonMap::Build(uint32 Landblock, const TMap<uint32, FAcEnvCell>& Cells, uint16 Start)
{
	FAcDungeonMapArea Area;
	Area.Landblock = Landblock;
	Area.StartCell = Start;
	Area.Cells = FindEnclosedArea(Landblock, Cells, Start);
	for (const TPair<uint32, FAcEnvCell>& Cell : Cells)
	{
		bool bSeenOutside = false;
		if ((Cell.Key >> 16) == Landblock && Cell.Value.TryGetSeenOutside(bSeenOutside) && bSeenOutside)
		{
			Area.bLandblockHasBuildings = true;
			break;
		}
	}
	TArray<uint16> Ordered = Area.Cells.Array();
	Ordered.Sort(); // the same faces in the same order on every build
	for (const uint16 Index : Ordered)
	{
		const FAcEnvCell& Cell = Cells.FindChecked((Landblock << 16) | Index);
		AddCellFaces(Index, Cell, Area);
		TArray<uint16>& Neighbours = Area.Neighbours.Add(Index);
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (Area.Cells.Contains(Portal.OtherCell))
			{
				Neighbours.AddUnique(Portal.OtherCell);
			}
		}
	}
	FindOpenings(Area, Cells);
	MarkRamps(Area);
	AssignLevels(Area);
	MarkDrops(Area);
	return Area;
}

void AcDungeonMap::FindOpenings(FAcDungeonMapArea& Area, const TMap<uint32, FAcEnvCell>& Cells)
{
	TArray<uint16> Ordered = Area.Cells.Array();
	Ordered.Sort();
	for (const uint16 Index : Ordered)
	{
		const FAcEnvCell* Cell = Cells.Find((Area.Landblock << 16) | Index);
		if (!Cell)
		{
			continue;
		}
		for (const FAcEnvCellPortal& Portal : Cell->Portals)
		{
			// Each opening once, between two of the area's cells.
			if (Portal.OtherCell <= Index || !Area.Cells.Contains(Portal.OtherCell) || !Portal.bHasBounds || !Portal.bHasPlane)
			{
				continue;
			}
			const FVector Normal = Cell->AcRot.RotateVector(Portal.PlaneNormal);
			if (FMath::Abs(Normal.Z) >= FloorNormalZ)
			{
				// Through a floor: a pit or a shaft. Its footprint is the opening's box seen from above.
				FAcDungeonMapShaft& Shaft = Area.Shafts.AddDefaulted_GetRef();
				Shaft.Cell = Index;
				Shaft.OtherCell = Portal.OtherCell;
				const FAcEnvCell* Other = Cells.Find((Area.Landblock << 16) | Portal.OtherCell);
				Shaft.UpperCell = Other && Other->AcPos.Z > Cell->AcPos.Z ? Portal.OtherCell : Index;
				float SumZ = 0.0f;
				for (const FVector2D& Corner : { FVector2D(Portal.Min.X, Portal.Min.Y), FVector2D(Portal.Max.X, Portal.Min.Y),
					FVector2D(Portal.Max.X, Portal.Max.Y), FVector2D(Portal.Min.X, Portal.Max.Y) })
				{
					const FVector Block = Cell->AcPos + Cell->AcRot.RotateVector(
						FVector(Corner.X, Corner.Y, (Portal.Min.Z + Portal.Max.Z) * 0.5));
					Shaft.Points.Add(FVector2f(static_cast<float>(Block.X), static_cast<float>(Block.Y)));
					SumZ += static_cast<float>(Block.Z);
				}
				Shaft.Z = SumZ / 4.0f;
				continue;
			}
			const FVector2f Across = FVector2f(static_cast<float>(Normal.X), static_cast<float>(Normal.Y)).GetSafeNormal();
			if (FMath::Abs(Normal.Z) >= WallNormalZ || Across.IsNearlyZero())
			{
				continue;
			}
			const FVector2f Tangent(-Across.Y, Across.X);
			float Low = TNumericLimits<float>::Max();
			float High = TNumericLimits<float>::Lowest();
			FAcDungeonMapOpening Opening;
			Opening.MinZ = TNumericLimits<float>::Max();
			Opening.MaxZ = TNumericLimits<float>::Lowest();
			float Offset = 0.0f;
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const FVector Local((Corner & 1) ? Portal.Max.X : Portal.Min.X, (Corner & 2) ? Portal.Max.Y : Portal.Min.Y,
					(Corner & 4) ? Portal.Max.Z : Portal.Min.Z);
				const FVector Block = Cell->AcPos + Cell->AcRot.RotateVector(Local);
				const FVector2f Flat(static_cast<float>(Block.X), static_cast<float>(Block.Y));
				Low = FMath::Min(Low, FVector2f::DotProduct(Flat, Tangent));
				High = FMath::Max(High, FVector2f::DotProduct(Flat, Tangent));
				Offset += FVector2f::DotProduct(Flat, Across) / 8.0f;
				Opening.MinZ = FMath::Min(Opening.MinZ, static_cast<float>(Block.Z));
				Opening.MaxZ = FMath::Max(Opening.MaxZ, static_cast<float>(Block.Z));
			}
			if (High - Low < 0.3f)
			{
				continue;
			}
			Opening.A = Across * Offset + Tangent * Low;
			Opening.B = Across * Offset + Tangent * High;
			Area.Openings.Add(Opening);
		}
	}
}

// The distance from a point to a convex polygon: 0 inside, else to the nearest edge.
static float DistanceToConvex(TArrayView<const FVector2f> Convex, const FVector2f& Point)
{
	bool bInside = Convex.Num() >= 3;
	float Sign = 0.0f;
	float Nearest = TNumericLimits<float>::Max();
	for (int32 Index = 0; Index < Convex.Num(); ++Index)
	{
		const FVector2f& A = Convex[Index];
		const FVector2f& B = Convex[(Index + 1) % Convex.Num()];
		const float Cross = FVector2f::CrossProduct(B - A, Point - A);
		if (Cross != 0.0f)
		{
			bInside &= Sign == 0.0f || FMath::Sign(Cross) == Sign;
			Sign = FMath::Sign(Cross);
		}
		const FVector2f Edge = B - A;
		const float T = Edge.IsNearlyZero() ? 0.0f : FMath::Clamp(FVector2f::DotProduct(Point - A, Edge) / Edge.SizeSquared(), 0.0f, 1.0f);
		Nearest = FMath::Min(Nearest, FVector2f::Distance(Point, A + Edge * T));
	}
	return bInside ? 0.0f : Nearest;
}

void AcDungeonMap::MarkRamps(FAcDungeonMapArea& Area)
{
	// A slope is a ramp when its high edge meets level floor at its top height, or meets a ramp that carries on up from
	// there (a long stair run is several slopes in a row). Ramps are found from the top down, so a chain is marked one
	// slope per pass; a cave tunnel's sloping sides sit beside each other at one height and never carry on up.
	bool bChanged = true;
	for (int32 Pass = 0; bChanged && Pass < Area.Floors.Num(); ++Pass)
	{
		bChanged = false;
		for (FAcDungeonMapFloor& Slope : Area.Floors)
		{
			if (!Slope.bSloped || Slope.bRamp)
			{
				continue;
			}
			Slope.bRamp = Area.Floors.ContainsByPredicate([&Slope](const FAcDungeonMapFloor& Next)
			{
				const float MeetZ = Next.bSloped ? Next.MinZ : Next.MaxZ;
				return (!Next.bSloped || (Next.bRamp && Next.MaxZ > Slope.MaxZ + RampMeetMetres)) &&
					FMath::Abs(MeetZ - Slope.MaxZ) <= RampMeetMetres && DistanceToConvex(Next.Points, Slope.Top) <= RampMeetMetres;
			});
			bChanged |= Slope.bRamp;
		}
	}
}

void AcDungeonMap::MarkDrops(FAcDungeonMapArea& Area)
{
	// Each cell's level floor heights (stairs and ramps are not ground one stands at the edge of).
	TMap<uint16, TArray<float>> FloorHeights;
	for (const FAcDungeonMapFloor& Floor : Area.Floors)
	{
		if (!Floor.bSloped)
		{
			FloorHeights.FindOrAdd(Floor.Cell).Add(Floor.MaxZ);
		}
	}
	auto HasFloorAt = [&FloorHeights](uint16 Cell, float Z)
	{
		const TArray<float>* Heights = FloorHeights.Find(Cell);
		return Heights && Heights->ContainsByPredicate([Z](float Height) { return FMath::Abs(Height - Z) <= DropFloorMetres; });
	};
	for (FAcDungeonMapShaft& Shaft : Area.Shafts)
	{
		Shaft.Level = FindLevel(Area, Shaft.Z);
		const TArray<uint16>* Neighbours = Area.Neighbours.Find(Shaft.UpperCell);
		Shaft.bDrop = !HasFloorAt(Shaft.UpperCell, Shaft.Z) && Neighbours &&
			Neighbours->ContainsByPredicate([&](uint16 Neighbour) { return HasFloorAt(Neighbour, Shaft.Z); });
	}
}

void AcDungeonMap::HatchConvexAcross(TArrayView<const FVector2f> Convex, float Spacing, const FVector2f& InAlong,
	TArray<FAcDungeonMapSegment>& OutSegments)
{
	const FVector2f Along = InAlong.GetSafeNormal();
	if (Convex.Num() < 3 || Spacing <= UE_KINDA_SMALL_NUMBER || Along.IsNearlyZero())
	{
		return;
	}
	float Low = TNumericLimits<float>::Max();
	float High = TNumericLimits<float>::Lowest();
	for (const FVector2f& Point : Convex)
	{
		const float Projected = FVector2f::DotProduct(Point, Along);
		Low = FMath::Min(Low, Projected);
		High = FMath::Max(High, Projected);
	}
	const int32 Count = FMath::Min(FMath::FloorToInt32((High - Low) / Spacing), MaximumHatchStrokes);
	const float Start = Low + ((High - Low) - Count * Spacing) * 0.5f + Spacing * 0.5f;
	for (int32 Stroke = 0; Stroke < Count; ++Stroke)
	{
		const float At = Start + Stroke * Spacing;
		FVector2f Ends[2];
		int32 Found = 0;
		for (int32 Index = 0; Index < Convex.Num() && Found < 2; ++Index)
		{
			const FVector2f& P = Convex[Index];
			const FVector2f& Q = Convex[(Index + 1) % Convex.Num()];
			const float DistanceP = FVector2f::DotProduct(P, Along) - At;
			const float DistanceQ = FVector2f::DotProduct(Q, Along) - At;
			if ((DistanceP < 0.0f) != (DistanceQ < 0.0f))
			{
				Ends[Found++] = P + (Q - P) * (DistanceP / (DistanceP - DistanceQ));
			}
		}
		if (Found == 2)
		{
			OutSegments.Add({ Ends[0], Ends[1] });
		}
	}
}

bool AcDungeonMap::IsDoorInKnownRoom(const FAcDungeonMapArea& Area, uint16 Cell, const TSet<uint16>* Visited,
	const TSet<uint16>* Glimpsed, bool bRevealAll)
{
	auto IsKnown = [Visited, Glimpsed](uint16 Candidate)
	{
		return (Visited && Visited->Contains(Candidate)) || (Glimpsed && Glimpsed->Contains(Candidate));
	};
	if (bRevealAll || IsKnown(Cell))
	{
		return true;
	}
	const TArray<uint16>* Neighbours = Area.Neighbours.Find(Cell);
	return Neighbours && Neighbours->ContainsByPredicate(IsKnown);
}

FVector2f AcDungeonMap::CompassDirection(float AngleDegrees)
{
	const float Radians = FMath::DegreesToRadians(AngleDegrees);
	return FVector2f(FMath::Sin(Radians), FMath::Cos(Radians));
}

float AcDungeonMap::WidthAngleDegrees(const FQuat& Rotation)
{
	const FVector Width = Rotation.RotateVector(FVector::XAxisVector);
	const float Degrees = FMath::RadiansToDegrees(FMath::Atan2(static_cast<float>(Width.X), static_cast<float>(Width.Y)));
	// Into 0..360, with a hair under a full turn (rounding about north) taken as north, not 360.
	const float Turned = Degrees < 0.0f ? Degrees + 360.0f : Degrees;
	return Turned >= 360.0f - 1e-3f ? 0.0f : Turned;
}

FAcDungeonMapSegment AcDungeonMap::FindDoorSpan(const FAcDungeonMapArea& Area, const FVector& Position, float AngleDegrees)
{
	const FVector2f At(static_cast<float>(Position.X), static_cast<float>(Position.Y));
	const FVector2f Width = CompassDirection(AngleDegrees);
	const FAcDungeonMapOpening* Best = nullptr;
	float BestDistance = 0.6f;
	for (const FAcDungeonMapOpening& Opening : Area.Openings)
	{
		const FVector2f Along = (Opening.B - Opening.A).GetSafeNormal();
		const float Length = FVector2f::Distance(Opening.A, Opening.B);
		const float Projected = FVector2f::DotProduct(At - Opening.A, Along);
		if (FMath::Abs(FVector2f::DotProduct(Along, Width)) < 0.9f || Projected < -0.25f || Projected > Length + 0.25f ||
			static_cast<float>(Position.Z) < Opening.MinZ - 0.5f || static_cast<float>(Position.Z) > Opening.MaxZ)
		{
			continue;
		}
		const FVector2f Across(-Along.Y, Along.X);
		const float Distance = FMath::Abs(FVector2f::DotProduct(At - Opening.A, Across));
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = &Opening;
		}
	}
	if (Best)
	{
		return { Best->A, Best->B };
	}
	return { At - Width * (DefaultDoorMetres * 0.5f), At + Width * (DefaultDoorMetres * 0.5f) };
}

static float PolygonArea(const TArray<FVector2f>& Points)
{
	float Twice = 0.0f;
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		Twice += FVector2f::CrossProduct(Points[Index], Points[(Index + 1) % Points.Num()]);
	}
	return FMath::Abs(Twice) * 0.5f;
}

void AcDungeonMap::AssignLevels(FAcDungeonMapArea& Area)
{
	// Level floor area by height (to the decimetre), then the heights with enough floor become levels.
	TMap<int32, float> AreaByHeight;
	for (const FAcDungeonMapFloor& Floor : Area.Floors)
	{
		if (!Floor.bSloped)
		{
			AreaByHeight.FindOrAdd(FMath::RoundToInt32(Floor.MinZ * 10.0f)) += PolygonArea(Floor.Points);
		}
	}
	// The main floor (the height with the most level floor) anchors the 6 m grid; each band that holds a large
	// level floor is a level, at its largest floor height.
	TPair<int32, float> Main(0, -1.0f);
	for (const TPair<int32, float>& Height : AreaByHeight)
	{
		if (Height.Value > Main.Value)
		{
			Main = Height;
		}
	}
	const float Anchor = Main.Key / 10.0f;
	TMap<int32, TPair<float, float>> Bands; // band -> (height, area)
	for (const TPair<int32, float>& Height : AreaByHeight)
	{
		if (Height.Value < LevelMinimumArea && Height.Key != Main.Key)
		{
			continue;
		}
		const float Z = Height.Key / 10.0f;
		const int32 Band = FindBand(Z, Anchor);
		TPair<float, float>& Best = Bands.FindOrAdd(Band, TPair<float, float>(Z, -1.0f));
		if (Height.Value > Best.Value)
		{
			Best = TPair<float, float>(Z, Height.Value);
		}
	}
	TArray<int32> Ordered;
	Bands.GetKeys(Ordered);
	Ordered.Sort([](int32 A, int32 B) { return A > B; }); // highest first: "Level 1" is the top
	Area.LevelAnchor = Anchor;
	Area.LevelBands = Ordered;
	Area.LevelHeights.Reset();
	for (const int32 Band : Ordered)
	{
		Area.LevelHeights.Add(Bands.FindChecked(Band).Key);
	}
	for (FAcDungeonMapFloor& Floor : Area.Floors)
	{
		Floor.Level = FindLevel(Area, (Floor.MinZ + Floor.MaxZ) * 0.5f);
	}
	for (FAcDungeonMapWall& Wall : Area.Walls)
	{
		// A wall stands on the highest level at or just below its base (a tall wall's upper faces too).
		Wall.Level = INDEX_NONE;
		for (int32 Index = 0; Index < Area.LevelHeights.Num(); ++Index)
		{
			if (Area.LevelHeights[Index] <= Wall.MinZ + 0.5f)
			{
				Wall.Level = Index;
				break;
			}
		}
		if (Wall.Level == INDEX_NONE)
		{
			Wall.Level = FindLevel(Area, Wall.MinZ);
		}
	}
}

int32 AcDungeonMap::FindBand(float Z, float Anchor)
{
	// Half a step (3 m) or less from a band joins it, toward the main floor: a mezzanine never makes a level.
	const float Steps = FMath::Abs(Z - Anchor) / LevelSpacingMetres;
	return static_cast<int32>(FMath::FloorToFloat(Steps + 0.5f - UE_KINDA_SMALL_NUMBER)) * (Z >= Anchor ? 1 : -1);
}

int32 AcDungeonMap::FindFloorAt(const FAcDungeonMapArea& Area, const FVector2f& Point, int32 Level)
{
	int32 Found = INDEX_NONE;
	for (int32 Index = 0; Index < Area.Floors.Num(); ++Index)
	{
		const FAcDungeonMapFloor& Floor = Area.Floors[Index];
		if (Floor.Level != Level || DistanceToConvex(Floor.Points, Point) > 0.0f)
		{
			continue;
		}
		if (!Floor.bSloped)
		{
			return Index;
		}
		if (Found == INDEX_NONE)
		{
			Found = Index;
		}
	}
	return Found;
}

int32 AcDungeonMap::FindLevel(const FAcDungeonMapArea& Area, float Z)
{
	const int32 InBand = Area.LevelBands.IndexOfByKey(FindBand(Z, Area.LevelAnchor));
	if (InBand != INDEX_NONE)
	{
		return InBand;
	}
	int32 Best = 0;
	for (int32 Index = 1; Index < Area.LevelHeights.Num(); ++Index)
	{
		if (FMath::Abs(Area.LevelHeights[Index] - Z) < FMath::Abs(Area.LevelHeights[Best] - Z))
		{
			Best = Index;
		}
	}
	return Best;
}

TSet<uint16> AcDungeonMap::FindGlimpsed(const FAcDungeonMapArea& Area, const TSet<uint16>& Visited)
{
	TSet<uint16> Glimpsed;
	for (const uint16 Cell : Visited)
	{
		if (const TArray<uint16>* Neighbours = Area.Neighbours.Find(Cell))
		{
			for (const uint16 Neighbour : *Neighbours)
			{
				if (!Visited.Contains(Neighbour))
				{
					Glimpsed.Add(Neighbour);
				}
			}
		}
	}
	return Glimpsed;
}

bool AcDungeonMap::IsFloorInSlice(const FAcDungeonMapFloor& Floor, float FootZ)
{
	return Floor.MaxZ >= FootZ - FloorSliceMetres && Floor.MinZ <= FootZ + FloorSliceMetres;
}

bool AcDungeonMap::IsWallInSlice(const FAcDungeonMapWall& Wall, float FootZ)
{
	// The wall stands in the space just above the player's floor: its base no higher than head
	// height and its top above the floor, so the walls of the levels above and below drop out.
	return Wall.MinZ <= FootZ + 2.0f && Wall.MaxZ >= FootZ + 0.3f;
}

FVector2f AcDungeonMap::ToRadar(const FVector2f& Point, const FVector2f& Player, float HeadingDegrees)
{
	const FVector2f Delta = Point - Player;
	float Sin = 0.0f;
	float Cos = 0.0f;
	FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(HeadingDegrees));
	const float Right = Delta.X * Cos - Delta.Y * Sin;
	const float Forward = Delta.X * Sin + Delta.Y * Cos;
	return FVector2f(Right, -Forward);
}

TArray<FVector2f> AcDungeonMap::ClipConvexToCircle(TArrayView<const FVector2f> Convex, const FVector2f& Center,
	float Radius, int32 Segments)
{
	TArray<FVector2f> Current(Convex.GetData(), Convex.Num());
	TArray<FVector2f> Next;
	const int32 Sides = FMath::Max(Segments, 3);
	for (int32 Side = 0; Side < Sides && Current.Num() >= 3; ++Side)
	{
		const float A0 = 2.0f * UE_PI * static_cast<float>(Side) / static_cast<float>(Sides);
		const float A1 = 2.0f * UE_PI * static_cast<float>(Side + 1) / static_cast<float>(Sides);
		const FVector2f EdgeStart = Center + FVector2f(FMath::Cos(A0), FMath::Sin(A0)) * Radius;
		const FVector2f EdgeEnd = Center + FVector2f(FMath::Cos(A1), FMath::Sin(A1)) * Radius;
		const FVector2f Edge = EdgeEnd - EdgeStart;
		// Inside is the side of the edge the centre lies on, whatever the polygon's winding.
		const float CenterSide = FVector2f::CrossProduct(Edge, Center - EdgeStart);
		auto Inside = [&](const FVector2f& Point)
		{
			return FVector2f::CrossProduct(Edge, Point - EdgeStart) * CenterSide >= 0.0f;
		};
		Next.Reset();
		for (int32 Index = 0; Index < Current.Num(); ++Index)
		{
			const FVector2f& From = Current[Index];
			const FVector2f& To = Current[(Index + 1) % Current.Num()];
			const bool bFromInside = Inside(From);
			const bool bToInside = Inside(To);
			if (bFromInside)
			{
				Next.Add(From);
			}
			if (bFromInside != bToInside)
			{
				const float FromSide = FVector2f::CrossProduct(Edge, From - EdgeStart);
				const float ToSide = FVector2f::CrossProduct(Edge, To - EdgeStart);
				const float Denominator = FromSide - ToSide;
				const float T = FMath::IsNearlyZero(Denominator) ? 0.0f : FromSide / Denominator;
				Next.Add(From + (To - From) * T);
			}
		}
		Swap(Current, Next);
	}
	if (Current.Num() < 3)
	{
		Current.Reset();
	}
	return Current;
}

bool AcDungeonMap::ClipSegmentToCircle(FVector2f& InOutA, FVector2f& InOutB, const FVector2f& Center, float Radius)
{
	const FVector2f Direction = InOutB - InOutA;
	const FVector2f FromCenter = InOutA - Center;
	const float A = FVector2f::DotProduct(Direction, Direction);
	const float B = 2.0f * FVector2f::DotProduct(FromCenter, Direction);
	const float C = FVector2f::DotProduct(FromCenter, FromCenter) - Radius * Radius;
	if (A <= UE_SMALL_NUMBER)
	{
		return C <= 0.0f;
	}
	const float Discriminant = B * B - 4.0f * A * C;
	if (Discriminant < 0.0f)
	{
		return false;
	}
	const float Root = FMath::Sqrt(Discriminant);
	const float T0 = FMath::Max(0.0f, (-B - Root) / (2.0f * A));
	const float T1 = FMath::Min(1.0f, (-B + Root) / (2.0f * A));
	if (T0 >= T1)
	{
		return false;
	}
	const FVector2f Start = InOutA;
	InOutA = Start + Direction * T0;
	InOutB = Start + Direction * T1;
	return true;
}

void AcDungeonMap::HatchConvex(TArrayView<const FVector2f> Convex, float Spacing, TArray<FAcDungeonMapSegment>& OutSegments)
{
	if (Convex.Num() < 3 || Spacing <= UE_KINDA_SMALL_NUMBER)
	{
		return;
	}
	// Strokes across the run: a ramp's longest side runs along its slope.
	FVector2f Along = FVector2f::ZeroVector;
	for (int32 Index = 0; Index < Convex.Num(); ++Index)
	{
		const FVector2f Edge = Convex[(Index + 1) % Convex.Num()] - Convex[Index];
		if (Edge.SizeSquared() > Along.SizeSquared())
		{
			Along = Edge;
		}
	}
	if (Along.IsNearlyZero())
	{
		return;
	}
	HatchConvexAcross(Convex, Spacing, Along, OutSegments);
}

void AcDungeonMap::DashSegment(const FVector2f& A, const FVector2f& B, float Dash, float Gap, TArray<FAcDungeonMapSegment>& OutSegments)
{
	const float Length = FVector2f::Distance(A, B);
	if (Length <= UE_KINDA_SMALL_NUMBER || Dash <= UE_KINDA_SMALL_NUMBER)
	{
		return;
	}
	const FVector2f Direction = (B - A) / Length;
	const float Period = Dash + FMath::Max(Gap, 0.0f);
	const int32 Count = FMath::Min(FMath::CeilToInt32(Length / Period), MaximumDashes);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float At = Index * Period;
		OutSegments.Add({ A + Direction * At, A + Direction * FMath::Min(At + Dash, Length) });
	}
}
