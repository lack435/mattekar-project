#include "AcOlthoiWideRoomGeneratorSpine.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorTube.h"
#include "Templates/Tuple.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Cross;
using AcOlthoiGeneratorMath::Hypot;
using AcOlthoiGeneratorMath::Distance2;
using AcOlthoiGeneratorMath::Distance3;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::RoundHalfEven;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Cos;
using AcOlthoiGeneratorMath::Atan2;
using AcOlthoiGeneratorMath::Tau;
using AcOlthoiGeneratorMath::Pi;

namespace
{
	/** One network.json floor or crown path. */
	struct FPathSpec
	{
		FString Name;
		EKind Kind = EKind::Floor;
		double Radius = 0.0;
		double Seed = 0.0;
		TArray<FVector2D> Points;
		TArray<double> Lights;
		bool bBuryStart = false;
		bool bBuryEnd = false;
		bool bGill = false;
		double GillAt = 0.0;
		double GillScale = 1.0;
	};

	/** spine.generate's routes entry; the ring at a route's end, in the room frame. */
	struct FRoute
	{
		FPathSpec Spec;
		TArray<FHit> Points;
		TArray<double> Distances;
		FRing Rings[4];
		bool bRings[4] = {};
	};
}

static FPathSpec ReadPath(const FJsonObject& Path, EKind Kind)
{
	FPathSpec Spec;
	Spec.Name = Path.GetStringField(TEXT("name"));
	Spec.Kind = Kind;
	Spec.Radius = Path.GetNumberField(TEXT("radius"));
	Spec.Seed = Path.GetNumberField(TEXT("seed"));
	for (const TSharedPtr<FJsonValue>& Point : Path.GetArrayField(TEXT("points"))) { Spec.Points.Add(Point2(Point)); }
	Spec.Lights = Numbers(Path, TEXT("lights"));
	Path.TryGetBoolField(TEXT("bury_start"), Spec.bBuryStart);
	Path.TryGetBoolField(TEXT("bury_end"), Spec.bBuryEnd);
	const TSharedPtr<FJsonObject>* Gill = nullptr;
	if (Path.TryGetObjectField(TEXT("gill"), Gill))
	{
		Spec.bGill = true;
		Spec.GillAt = (*Gill)->GetNumberField(TEXT("at"));
		Spec.GillScale = (*Gill)->GetNumberField(TEXT("scale"));
	}
	return Spec;
}

static bool PathSamples(const FPathSpec& Spec, const FFrame& Frame, const FSurfaces& Surfaces, TArray<FHit>& OutPoints,
	TArray<double>& OutDistances, TArray<TTuple<uint32, int32, int32>>& OutChunks, FString& OutError)
{
	TArray<FVector2D> Controls;
	for (const FVector2D& Point : Spec.Points) { Controls.Emplace(Point.X * Frame.Half[0], Point.Y * Frame.Half[1]); }
	TArray<double> Lengths;
	for (int32 Index = 0; Index + 1 < Controls.Num(); ++Index)
	{
		Lengths.Add(Distance2(Controls[Index].X, Controls[Index].Y, Controls[Index + 1].X, Controls[Index + 1].Y));
	}
	const int32 Count = FMath::Max(8, static_cast<int32>(std::ceil(Sum(Lengths) / 12.5)));
	OutPoints.Reset();
	OutDistances = {0.};
	for (int32 Index = 0; Index <= Count; ++Index)
	{
		const FVector2D Point = Section::Curve(Controls, static_cast<double>(Index) / Count);
		const TOptional<FHit> Hit = Surfaces.Sample(Spec.Kind, Point.X, Point.Y);
		if (!Hit) { OutError = FString::Printf(TEXT("Spine %s leaves its support"), *Spec.Name); return false; }
		OutPoints.Add(*Hit);
		if (Index) { OutDistances.Add(OutDistances.Last() + Distance3(OutPoints[Index - 1].Point, Hit->Point)); }
	}
	TArray<uint32> Owners;
	for (int32 Index = 0; Index + 1 < OutPoints.Num(); ++Index)
	{
		const FVector& A = OutPoints[Index].Point;
		const FVector& B = OutPoints[Index + 1].Point;
		const TOptional<FHit> Middle = Surfaces.Sample(Spec.Kind, (A.X + B.X) * .5, (A.Y + B.Y) * .5);
		if (!Middle) { OutError = TEXT("Spine crosses an unsupported opening"); return false; }
		Owners.Add(Middle->Owner);
	}
	OutChunks.Reset();
	int32 Start = 0;
	for (int32 Index = 1; Index <= Owners.Num(); ++Index)
	{
		if (Index == Owners.Num() || Owners[Index] != Owners[Start])
		{
			OutChunks.Emplace(Owners[Start], Start, Index);
			Start = Index;
		}
	}
	return true;
}

static bool AppendChunk(FMesh& Mesh, const FPathSpec& Spec, TConstArrayView<FHit> Samples, TConstArrayView<double> Distances,
	int32 Start, int32 End, int32 Level, const FSurfaces& Surfaces, const FFrame& Frame, const FOwner& Record, FRing& OutRing,
	FString& OutError)
{
	const TArray<int32> Rings = RingIndices(Start, End, Level);
	const int32 Sides = TubeSides[Level];
	const int32 Offset = Mesh.Vertices.Num();
	const double Phase = std::floor(Distances[Start] / 24.);
	for (const int32 Index : Rings)
	{
		const FVector& Centre = Samples[Index].Point;
		const FVector& Normal = Samples[Index].Normal;
		FVector Tangent{ForceInit};
		FVector Lateral{ForceInit};
		if (!Unit(SubtractPoints(Samples[FMath::Min(Samples.Num() - 1, Index + 1)].Point, Samples[FMath::Max(0, Index - 1)].Point), Tangent) ||
			!Unit(Cross(Normal, Tangent), Lateral))
		{
			OutError = TEXT("Degenerate spine frame");
			return false;
		}
		double Fade = Min(Min(1., Spec.bBuryStart ? Distances[Index] / 90. : 1.),
			Spec.bBuryEnd ? (Distances.Last() - Distances[Index]) / 90. : 1.);
		Fade = Fade * Fade * (3. - 2. * Fade);
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const double Angle = Tau * Side / Sides;
			double Across = 0.0;
			double Outward = 0.0;
			FVector4 Colour{ForceInit};
			Section::Sample(Spec.Radius, Distances[Index], Angle, Spec.Seed, Fade, Across, Outward, Colour);
			const double X = Centre.X + Lateral.X * Across;
			const double Y = Centre.Y + Lateral.Y * Across;
			const TOptional<FHit> Hit = Surfaces.Sample(Spec.Kind, X, Y);
			if (!Hit) { OutError = FString::Printf(TEXT("Spine %s is too close to an opening"), *Spec.Name); return false; }
			Mesh.Vertices.Add(Frame.OwnerPoint(Record, AddPoints(Hit->Point, ScalePoint(Hit->Normal, Outward))));
			Mesh.Uvs.Emplace(Distances[Index] / 24. - Phase, .5 + .48 * Sin(Angle));
			Mesh.Colors.Add(Colour);
		}
	}
	AppendTubeFaces(Mesh, Offset, Rings.Num(), Sides);
	AppendTubeCaps(Mesh, Offset, Rings.Num(), Sides, [&](int32 Ring)
	{
		return FVector2D(Distances[Rings[Ring]] / 24. - Phase, .5);
	});
	const int32 Last = Offset + (Rings.Num() - 1) * Sides;
	OutRing.Vertices = TArray<FVector>(Mesh.Vertices.GetData() + Last, Sides);
	OutRing.Uvs = TArray<FVector2D>(Mesh.Uvs.GetData() + Last, Sides);
	OutRing.Colors = TArray<FVector4>(Mesh.Colors.GetData() + Last, Sides);
	return true;
}

static int32 Nearest(TConstArrayView<double> Distances, double Target)
{
	int32 Best = 0;
	for (int32 Index = 1; Index < Distances.Num(); ++Index)
	{
		if (std::fabs(Distances[Index] - Target) < std::fabs(Distances[Best] - Target)) { Best = Index; }
	}
	return Best;
}

bool SeatGill(FOwners& Owners, const FFrame& Frame, double Radius, double Seed, double Fraction, double Scale,
	TConstArrayView<FHit> Points, TConstArrayView<double> Distances, FString& OutError)
{
	const int32 At = Nearest(Distances, Fraction * Distances.Last());
	const FHit& Hit = Points[At];
	FOwner* Owner = Owners.Find(Hit.Owner);
	if (!Owner || Owner->bCentralRoof || Owner->GillMount) { OutError = TEXT("Duplicate ceiling gill"); return false; }
	double Across = 0.0;
	double Crest = 0.0;
	FVector4 Colour{ForceInit};
	Section::Sample(Radius, Distances[At], 0., Seed, 1., Across, Crest, Colour);
	const FVector Seat = Frame.OwnerPoint(*Owner, AddPoints(Hit.Point, ScalePoint(Hit.Normal, Crest - 3.)));
	const FVector& First = Points[FMath::Max(0, At - 7)].Point;
	const FVector& Last = Points[FMath::Min(At + 7, Points.Num() - 1)].Point;
	const FVector Tangent = Frame.OwnerNormal(*Owner, SubtractPoints(Last, First));
	const double Heading = Atan2(Tangent.Y, Tangent.X);
	const double Yaw = (Heading + 33.6 * (Pi / 180.0)) * .5;
	const double Flat[2] = {Tangent.X, Tangent.Y};
	const double Pitch = -.5 * Atan2(Tangent.Z, Hypot(Flat));
	const double X = -Sin(Heading) * Sin(Pitch);
	const double Y = Cos(Heading) * Sin(Pitch);
	const double Cosine = Cos(Yaw);
	const double Sine = Sin(Yaw);
	const FPythonQuat Rotation{Cos(Pitch) * Cosine, X * Cosine + Y * Sine, Y * Cosine - X * Sine, Cos(Pitch) * Sine};
	FVector Anchor{ForceInit};
	FVector Throat{ForceInit};
	Rotate(FVector(-51.763 * Scale, -108.121 * Scale, 284. * Scale), Rotation, Anchor);
	Rotate(FVector(0., 0., (213.732 - 284.) * Scale), Rotation, Throat);
	FGillMount Mount;
	Mount.Translation = SubtractPoints(Seat, Anchor);
	Mount.Rotation = FVector4(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
	Mount.Scale = Scale;
	Mount.Emitter = AddPoints(Seat, Throat);
	Owner->GillMount = Mount;
	return true;
}

static bool SeatGill(FOwners& Owners, const FFrame& Frame, const FPathSpec& Spec, TConstArrayView<FHit> Points,
	TConstArrayView<double> Distances, FString& OutError)
{
	return SeatGill(Owners, Frame, Spec.Radius, Spec.Seed, Spec.GillAt, Spec.GillScale, Points, Distances, OutError);
}

double GuideOffset(TConstArrayView<FVector2D> Guide, double Height)
{
	for (int32 Index = 0; Index + 1 < Guide.Num(); ++Index)
	{
		const double A = Guide[Index].X;
		const double X = Guide[Index].Y;
		const double B = Guide[Index + 1].X;
		const double Y = Guide[Index + 1].Y;
		if (Height <= B)
		{
			const double T = Clamp01((Height - A) / (B - A));
			return X + (Y - X) * T * T * (3. - 2. * T);
		}
	}
	return Guide.Last().Y;
}

FVector FWallField::Chart(const FVector& Point) const
{
	return FVector(Dot(Point, Side), Point.Z, -Dot(Point, Direction));
}

FVector FWallField::Unchart(const FVector& Point) const
{
	return FVector(Side.X * Point.X - Direction.X * Point.Z + 0.0, Side.Y * Point.X - Direction.Y * Point.Z + 0.0,
		Side.Z * Point.X - Direction.Z * Point.Z + Point.Y);
}

void FWallField::Add(uint32 Cell, const FMesh& Mesh, TFunctionRef<FVector(const FVector&)> Transform)
{
	TArray<FVector> Vertices;
	for (const FVector& Vertex : Mesh.Vertices) { Vertices.Add(Chart(Transform(Vertex))); }
	TArray<int32> Triangles;
	const int32 Faces = Mesh.Triangles.Num();
	for (int32 Offset = 0; Offset + 2 < Faces; Offset += 3)
	{
		const FVector A = Vertices[Mesh.Triangles[Offset]];
		const FVector B = Vertices[Mesh.Triangles[Offset + 1]];
		const FVector C = Vertices[Mesh.Triangles[Offset + 2]];
		const FVector Normal = Cross(SubtractPoints(C, A), SubtractPoints(B, A));
		if (Normal.Z <= .02 * std::sqrt(Dot(Normal, Normal))) { continue; }
		// Limit rays to this wall's band, excluding distant roof folds.
		const FVector Polygon[3] = {A, B, C};
		TArray<FVector, TInlineAllocator<8>> Clipped;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FVector& Previous = Polygon[(Index + 2) % 3];
			const FVector& Current = Polygon[Index];
			const bool bBefore = Previous.Z <= -Minimum;
			const bool bAfter = Current.Z <= -Minimum;
			if (bBefore != bAfter)
			{
				const double T = (-Minimum - Previous.Z) / (Current.Z - Previous.Z);
				Clipped.Emplace(Previous.X + (Current.X - Previous.X) * T, Previous.Y + (Current.Y - Previous.Y) * T,
					Previous.Z + (Current.Z - Previous.Z) * T);
			}
			if (bAfter) { Clipped.Add(Current); }
		}
		const int32 First = Vertices.Num();
		Vertices.Append(Clipped);
		for (int32 Index = 1; Index + 1 < Clipped.Num(); ++Index) { Triangles.Append({First, First + Index, First + Index + 1}); }
	}
	Surfaces.Append(Cell, EKind::Wall, Vertices, Triangles);
}

TOptional<FHit> FWallField::Sample(double Across, double Height) const
{
	TOptional<FHit> Hit = Surfaces.Sample(EKind::Wall, Across, Height);
	if (Hit)
	{
		Hit->Point = Unchart(Hit->Point);
		Hit->Normal = Unchart(Hit->Normal);
	}
	return Hit;
}

TOptional<FHit> FWallField::Seat(const FVector& Point) const
{
	return Sample(Dot(Point, Side), Point.Z);
}

static TArray<FVector> FrameCorners(const FFrame& Frame, const FOwner& Record)
{
	TArray<FVector> Result;
	for (const double X : {Record.Low.X, Record.High.X})
	{
		for (const double Y : {Record.Low.Y, Record.High.Y})
		{
			for (const double Z : {Record.Low.Z, Record.High.Z}) { Result.Add(Frame.LocalOf(Record, FVector(X * 100, Y * 100, Z * 100))); }
		}
	}
	return Result;
}

static bool BuildWallField(const FOwners& Owners, const FFrame& Frame, const FVector2D& Direction, const FRoute& Floor,
	const FRoute& Crown, const FFitInputs& Inputs, FWallField& OutField, FString& OutError)
{
	FVector Axis{ForceInit};
	if (!Unit(FVector(Direction.X, Direction.Y, 0.0), Axis)) { OutError = TEXT("Degenerate spine frame"); return false; }
	OutField.Direction = Axis;
	OutField.Side = FVector(Axis.Y, -Axis.X, 0.);
	OutField.Minimum = Min(Dot(Floor.Points.Last().Point, Axis), Dot(Crown.Points.Last().Point, Axis)) - 100.;
	const double Across[2] = {Dot(Floor.Points.Last().Point, OutField.Side), Dot(Crown.Points.Last().Point, OutField.Side)};
	for (const TUniquePtr<FOwner>& Item : Owners.Items)
	{
		const FOwner& Record = *Item;
		const TArray<FVector> Corners = FrameCorners(Frame, Record);
		double Low = Dot(Corners[0], OutField.Side);
		double High = Low;
		for (const FVector& Corner : Corners)
		{
			Low = Min(Low, Dot(Corner, OutField.Side));
			High = Max(High, Dot(Corner, OutField.Side));
		}
		if (High < Min(Across[0], Across[1]) - 100. || Low > Max(Across[0], Across[1]) + 100.) { continue; }
		TArray<FMesh> Meshes;
		for (const TPair<FString, FLevels>& Group : Record.Groups.Items)
		{
			if (Group.Key == TEXT("floor") || Group.Key == TEXT("crown") || (Group.Key == TEXT("wall") && Record.ReuseGroup.IsEmpty()))
			{
				Meshes.Add(Group.Value[0]);
			}
		}
		if (!Record.ReuseGroup.IsEmpty())
		{
			const TSharedPtr<FJsonObject>* Group = nullptr;
			if (!Inputs.Groups->TryGetObjectField(Record.ReuseGroup, Group)) { OutError = TEXT("unknown hive group"); return false; }
			for (const TSharedPtr<FJsonValue>& Value : (*Group)->GetArrayField(TEXT("pieces")))
			{
				const FJsonObject& Piece = *Value->AsObject();
				const FString Finish = Piece.GetStringField(TEXT("finish"));
				if (Finish != TEXT("wall") && Finish != TEXT("join") && Finish != TEXT("lower")) { continue; }
				TArray<FMesh> Levels;
				if (!RecipeLevels(*Inputs.Recipe, TEXT("mesh/hive/") + Piece.GetStringField(TEXT("name")), Levels) || Levels.IsEmpty())
				{
					OutError = TEXT("hive wall piece missing from the recipe");
					return false;
				}
				FMesh& Mesh = Meshes.Add_GetRef(MoveTemp(Levels[0]));
				Mesh.Triangles = Reversed(Mesh.Triangles);
			}
		}
		for (const FMesh& Mesh : Meshes)
		{
			OutField.Add(Record.Cell, Mesh, [&](const FVector& Point) { return Frame.LocalOf(Record, Point); });
		}
	}
	return true;
}

static bool AppendClimb(FOwners& Owners, const FFrame& Frame, const TMap<FString, FRoute>& Routes, const FJsonObject& Spec,
	const FFitInputs& Inputs, FString& OutError)
{
	const FRoute* Floor = Routes.Find(TEXT("floor/") + Spec.GetStringField(TEXT("floor")));
	const FRoute* Crown = Routes.Find(TEXT("crown/") + Spec.GetStringField(TEXT("crown")));
	if (!Floor || !Crown) { OutError = TEXT("climb route missing"); return false; }
	const TArray<double> Direction = Numbers(Spec, TEXT("direction"));
	TArray<FVector2D> Guide;
	for (const TSharedPtr<FJsonValue>& Point : Spec.GetArrayField(TEXT("guide"))) { Guide.Add(Point2(Point)); }
	const double Seed = Spec.GetNumberField(TEXT("seed"));
	FWallField Field;
	if (!BuildWallField(Owners, Frame, FVector2D(Direction[0], Direction[1]), *Floor, *Crown, Inputs, Field, OutError)) { return false; }
	// route_samples
	const FHit& First = Floor->Points.Last();
	const FHit& Final = Crown->Points.Last();
	const FVector A = Field.Chart(First.Point);
	const FVector B = Field.Chart(Final.Point);
	const int32 Count = FMath::Max(16, static_cast<int32>(std::ceil(Distance3(A, B) / 10.)));
	TArray<FHit> Samples;
	for (int32 Index = 0; Index <= Count; ++Index)
	{
		const double T = static_cast<double>(Index) / Count;
		const double Shift = GuideOffset(Guide, T) * Max(Frame.Half[0], Frame.Half[1]);
		const TOptional<FHit> Hit = Field.Sample(A.X + (B.X - A.X) * T + Shift, A.Y + (B.Y - A.Y) * T);
		if (!Hit) { OutError = TEXT("Wall spine leaves its displayed support"); return false; }
		Samples.Add(*Hit);
	}
	Samples[0] = First;
	Samples.Last() = Final;
	TArray<double> Distances{0.};
	for (int32 Index = 1; Index < Samples.Num(); ++Index)
	{
		Distances.Add(Distances.Last() + Distance3(Samples[Index - 1].Point, Samples[Index].Point));
	}
	TArray<TTuple<uint32, int32, int32>> Chunks;
	int32 Start = 0;
	for (int32 Index = 1; Index < Samples.Num(); ++Index)
	{
		if (Index == Samples.Num() - 1 || Samples[Index].Owner != Samples[Start].Owner)
		{
			Chunks.Emplace(Samples[Start].Owner, Start, Index);
			Start = Index;
		}
	}
	const double Total = Distances.Last();
	for (const TTuple<uint32, int32, int32>& Chunk : Chunks)
	{
		FOwner* Record = Owners.Find(Chunk.Get<0>());
		if (!Record) { OutError = TEXT("climb owner missing"); return false; }
		for (int32 Level = 0; Level < 4; ++Level)
		{
			if (!Floor->bRings[Level] || !Crown->bRings[Level]) { OutError = TEXT("climb route has no end ring"); return false; }
			FMesh& Mesh = Record->Spines.FindOrAdd(TEXT("wall"))[Level];
			const TArray<int32> Rings = RingIndices(Chunk.Get<1>(), Chunk.Get<2>(), Level);
			const int32 Sides = TubeSides[Level];
			const int32 Offset = Mesh.Vertices.Num();
			const double FirstUv = Floor->Rings[Level].Uvs[0].X;
			const double EndUv = Crown->Rings[Level].Uvs[0].X;
			double Phase = EndUv - (FirstUv + Total / 24.);
			Phase -= RoundHalfEven(Phase);
			for (const int32 Index : Rings)
			{
				const FVector& Centre = Samples[Index].Point;
				const FVector& Normal = Samples[Index].Normal;
				const double T = Distances[Index] / Total;
				FVector Tangent{ForceInit};
				FVector Lateral{ForceInit};
				if (!Unit(SubtractPoints(Samples[FMath::Min(Index + 1, Samples.Num() - 1)].Point, Samples[FMath::Max(0, Index - 1)].Point), Tangent) ||
					!Unit(Cross(Normal, Tangent), Lateral))
				{
					OutError = TEXT("Degenerate spine frame");
					return false;
				}
				const double Radius = Floor->Spec.Radius * (1 - T) + Crown->Spec.Radius * T;
				for (int32 Side = 0; Side < Sides; ++Side)
				{
					FVector Point{ForceInit};
					FVector2D Uv{ForceInit};
					FVector4 Colour{ForceInit};
					if (Index == 0 || Index == Samples.Num() - 1)
					{
						const FRing& Ring = (Index == 0 ? Floor : Crown)->Rings[Level];
						const int32 At = Index == 0 ? Side : (Sides - Side) % Sides;
						Point = Ring.Vertices[At];
						Uv = Ring.Uvs[At];
						Colour = Ring.Colors[At];
						if (Index == Samples.Num() - 1) { Uv.X = Uv.X + RoundHalfEven(FirstUv + Total / 24. + Phase - EndUv); }
					}
					else
					{
						const double Angle = Tau * Side / Sides;
						double Across = 0.0;
						double Outward = 0.0;
						Section::Sample(Radius, Distances[Index], Angle, Seed, 1., Across, Outward, Colour);
						const TOptional<FHit> Contact = Field.Seat(AddPoints(Centre, ScalePoint(Lateral, Across)));
						if (!Contact) { OutError = TEXT("Wall spine leaves its displayed support"); return false; }
						Point = AddPoints(Contact->Point, ScalePoint(Contact->Normal, Outward));
						const double Turn = T * T * (3 - 2 * T);
						Uv = FVector2D(FirstUv + Distances[Index] / 24. + Phase * Turn, .5 + .48 * Sin(Angle + Pi * Turn));
					}
					Mesh.Vertices.Add(Frame.OwnerPoint(*Record, Point));
					Mesh.Uvs.Add(Uv);
					Mesh.Colors.Add(Colour);
				}
			}
			AppendTubeFaces(Mesh, Offset, Rings.Num(), Sides);
			AppendTubeCaps(Mesh, Offset, Rings.Num(), Sides, [&](int32 Ring)
			{
				return FVector2D(Mesh.Uvs[Offset + Ring * Sides].X, .5);
			});
		}
	}
	return true;
}

bool FitSpines(FOwners& Owners, TConstArrayView<FRow> Rows, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError)
{
	return GenerateSpines(Owners, Rows, Frame, *Inputs.Network, *Inputs.Network->GetObjectField(TEXT("light_preset")), nullptr, Inputs,
		OutError);
}

bool GenerateSpines(FOwners& Owners, TConstArrayView<FRow> Rows, const FFrame& Frame, const FJsonObject& Network,
	const FJsonObject& Preset, const FSurfaces* Fallback, const FFitInputs& Inputs, FString& OutError)
{
	FSurfaces Surfaces(Fallback);
	for (const TUniquePtr<FOwner>& Item : Owners.Items)
	{
		const FOwner& Record = *Item;
		for (const TPair<FString, FLevels>& Group : Record.Groups.Items)
		{
			if (Group.Key == TEXT("floor") || Group.Key == TEXT("crown"))
			{
				Surfaces.Append(Record.Cell, Group.Key == TEXT("floor") ? EKind::Floor : EKind::Crown, Group.Value[0],
					[&](const FVector& Point) { return Frame.LocalOf(Record, Point); });
			}
		}
	}
	// A narrow hive entrance can share a built floor with its tunnel. Fit only
	// the spine to that floor; never replace its independent finish or shell.
	for (const FRow& Row : Rows)
	{
		if (Row.bRoom || Owners.Find(Row.Cell)) { continue; }
		FRow Selected = Row;
		Selected.Patches.Reset();
		for (const FAcEnvCellPatch& Patch : Row.Patches)
		{
			if (Row.Surfaces.IsValidIndex(Patch.Slot) && Row.Surfaces[Patch.Slot] == CaveRampFinish && Patch.Normal.Z > .95)
			{
				Selected.Patches.Add(Patch);
			}
		}
		if (Selected.Patches.IsEmpty()) { continue; }
		FOwner& Record = Owners.Assign(Row.Cell);
		ResetOwner(Record, Row);
		TArray<FPatch> Patches;
		const uint32 Ramp[1] = {Row.Cell};
		if (!Describe(MakeArrayView(&Selected, 1), Ramp, Patches, OutError)) { return false; }
		for (const FPatch& Patch : Patches)
		{
			TArray<bool> Boundaries;
			Boundaries.Init(false, Patch.Outline.Num());
			const FMesh Mesh = Build(Patch, 100, [](ERole, double, double) { return 0.; }, Boundaries);
			Surfaces.Append(Row.Cell, EKind::Floor, Mesh, [&](const FVector& Point) { return Frame.LocalOf(Record, Point); });
		}
	}
	TMap<FString, FRoute> Routes;
	const bool bClosedEntryCorner = Owners.Items.ContainsByPredicate([](const TUniquePtr<FOwner>& Item)
	{
		return Item->ReuseGroup == TEXT("CornerARoof");
	});
	for (const EKind Kind : {EKind::Floor, EKind::Crown})
	{
		const TCHAR* KindName = Kind == EKind::Floor ? TEXT("floor") : TEXT("crown");
		for (const TSharedPtr<FJsonValue>& Path : Network.GetArrayField(KindName))
		{
			FPathSpec Spec = ReadPath(*Path->AsObject(), Kind);
			if (bClosedEntryCorner && Spec.Name == TEXT("upper_west_vault"))
			{
				// The closed corner cuts diagonally across the original endpoint.
				// Bury this unpaired branch on the same bank as its last control.
				Spec.Points.Last() = FVector2D(-.80, -.79);
			}
			FRoute& Route = Routes.Add(FString(KindName) + TEXT("/") + Spec.Name);
			Route.Spec = Spec;
			TArray<TTuple<uint32, int32, int32>> Chunks;
			if (!PathSamples(Spec, Frame, Surfaces, Route.Points, Route.Distances, Chunks, OutError)) { return false; }
			for (const TTuple<uint32, int32, int32>& Chunk : Chunks)
			{
				FOwner* Record = Owners.Find(Chunk.Get<0>());
				if (!Record) { OutError = TEXT("spine owner missing"); return false; }
				for (int32 Level = 0; Level < 4; ++Level)
				{
					FMesh& Mesh = Record->Spines.FindOrAdd(KindName)[Level];
					FRing Ring;
					if (!AppendChunk(Mesh, Spec, Route.Points, Route.Distances, Chunk.Get<1>(), Chunk.Get<2>(), Level, Surfaces, Frame,
						*Record, Ring, OutError))
					{
						return false;
					}
					if (Chunk.Get<2>() == Route.Points.Num() - 1)
					{
						for (FVector& Vertex : Ring.Vertices) { Vertex = Frame.LocalOf(*Record, Vertex); }
						Route.Rings[Level] = MoveTemp(Ring);
						Route.bRings[Level] = true;
					}
				}
			}
			if (Spec.bGill && !SeatGill(Owners, Frame, Spec, Route.Points, Route.Distances, OutError)) { return false; }
			for (const double Fraction : Spec.Lights)
			{
				const int32 At = Nearest(Route.Distances, Fraction * Route.Distances.Last());
				const FHit& Hit = Route.Points[At];
				double Across = 0.0;
				double Crest = 0.0;
				FVector4 Colour{ForceInit};
				Section::Sample(Spec.Radius, Route.Distances[At], 0., Spec.Seed, 1., Across, Crest, Colour);
				const FVector Location = AddPoints(Hit.Point, ScalePoint(Hit.Normal, Crest + 1.5));
				FOwner* Record = Owners.Find(Hit.Owner);
				if (!Record) { OutError = TEXT("light owner missing"); return false; }
				FSpineLight& Light = Record->SpineLights.AddDefaulted_GetRef();
				Light.Point = Frame.OwnerPoint(*Record, Location);
				Light.Normal = Frame.OwnerNormal(*Record, Hit.Normal);
				const TArray<double> Tint = Numbers(Preset, TEXT("colour"));
				Light.Colour = FVector(Tint[0], Tint[1], Tint[2]);
				Light.Power = Preset.GetNumberField(TEXT("power"));
				Light.Reach = Preset.GetNumberField(FString(KindName) + TEXT("_reach"));
				Light.Scale = Preset.GetNumberField(TEXT("scale"));
				Light.Falloff = Preset.GetNumberField(TEXT("falloff"));
			}
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Climbs = nullptr;
	if (Network.TryGetArrayField(TEXT("climbs"), Climbs))
	{
		for (const TSharedPtr<FJsonValue>& Climb : *Climbs)
		{
			if (!AppendClimb(Owners, Frame, Routes, *Climb->AsObject(), Inputs, OutError)) { return false; }
		}
	}
	Owners.Items.RemoveAll([](const TUniquePtr<FOwner>& Item) { return Item->Groups.IsEmpty() && Item->Spines.IsEmpty(); });
	return true;
}

bool Risers(const FMesh& Mesh, FMesh& OutMesh)
{
	TMap<int32, TSet<int32>> Neighbors;
	for (int32 Offset = 0; Offset + 2 < Mesh.Triangles.Num(); Offset += 3)
	{
		const int32 A = Mesh.Triangles[Offset];
		const int32 B = Mesh.Triangles[Offset + 1];
		const int32 C = Mesh.Triangles[Offset + 2];
		Neighbors.FindOrAdd(A).Append({B, C});
		Neighbors.FindOrAdd(B).Append({A, C});
		Neighbors.FindOrAdd(C).Append({A, B});
	}
	TSet<int32> Seen;
	TSet<int32> Selected;
	int32 Climbing = 0;
	for (const TPair<int32, TSet<int32>>& Pair : Neighbors)
	{
		if (Seen.Contains(Pair.Key)) { continue; }
		TArray<int32> Pending{Pair.Key};
		TArray<int32> Component;
		Seen.Add(Pair.Key);
		while (!Pending.IsEmpty())
		{
			const int32 Index = Pending.Pop();
			Component.Add(Index);
			for (const int32 Other : Neighbors[Index])
			{
				if (!Seen.Contains(Other)) { Seen.Add(Other); Pending.Add(Other); }
			}
		}
		double Highest = -INFINITY;
		for (const int32 Index : Component) { Highest = Max(Highest, Mesh.Vertices[Index].Z); }
		if (Highest > 300.)
		{
			Selected.Append(Component);
			++Climbing;
		}
	}
	if (Climbing != 2) { return false; }
	TArray<int32> Indices = Selected.Array();
	Indices.Sort();
	TMap<int32, int32> Remap;
	OutMesh = FMesh();
	for (const int32 Index : Indices)
	{
		Remap.Add(Index, OutMesh.Vertices.Num());
		OutMesh.Vertices.Add(Mesh.Vertices[Index]);
		OutMesh.Uvs.Add(Mesh.Uvs[Index]);
		OutMesh.Colors.Add(Mesh.Colors[Index]);
	}
	for (int32 Offset = 0; Offset + 2 < Mesh.Triangles.Num(); Offset += 3)
	{
		if (!Selected.Contains(Mesh.Triangles[Offset])) { continue; }
		for (int32 Corner = 0; Corner < 3; ++Corner) { OutMesh.Triangles.Add(Remap[Mesh.Triangles[Offset + Corner]]); }
	}
	return true;
}

FVector YawPoint(const FVector& Point, double Yaw)
{
	const double C = Cos(Yaw);
	const double S = Sin(Yaw);
	return FVector(C * Point.X - S * Point.Y, S * Point.X + C * Point.Y, Point.Z);
}

static FMesh Converted(const FMesh& Mesh, TFunctionRef<FVector(const FVector&)> Transform)
{
	FMesh Result;
	for (const FVector& Vertex : Mesh.Vertices) { Result.Vertices.Add(Transform(Vertex)); }
	Result.Uvs = Mesh.Uvs;
	Result.Colors = Mesh.Colors;
	Result.Triangles = Reversed(Mesh.Triangles);
	return Result;
}

static bool HasFinish(const FRow& Row, uint32 Finish)
{
	return Row.Faces.ContainsByPredicate([Finish](const FFace& Face) { return Face.Finish == Finish; });
}

bool Entrances(TConstArrayView<FRow> Rows, TConstArrayView<uint32> Slopes, TArray<FEntrance>& OutMatches, FString& OutError)
{
	OutMatches.Reset();
	const auto FindRow = [Rows](uint32 Cell) -> const FRow*
	{
		for (const FRow& Row : Rows) { if (Row.Cell == Cell) { return &Row; } }
		return nullptr;
	};
	for (const FRow& Room : Rows)
	{
		if (!Room.bRoom || !HasFinish(Room, GroundFinish) || !HasFinish(Room, WallFinish)) { continue; }
		for (const FFace& Face : Room.Faces)
		{
			const FVector& Normal = Face.Normal;
			if (Face.Finish != WallFinish || std::fabs(Normal.Z) > .0001 || std::fabs(Face.Distance + 5.) > .001) { continue; }
			const double Yaw = Atan2(-Normal.Y, Normal.X);
			const FVector Bank(Normal.X * .5144957, Normal.Y * .5144957, .8574929);
			if (!Room.Faces.ContainsByPredicate([&Bank](const FFace& Ground)
			{
				return Ground.Finish == GroundFinish && Max(Max(std::fabs(Ground.Normal.X - Bank.X), std::fabs(Ground.Normal.Y - Bank.Y)),
					std::fabs(Ground.Normal.Z - Bank.Z)) < .0001;
			}))
			{
				continue;
			}
			TArray<const FRow*> Matches;
			for (const FPortalRow& Portal : Room.Portals)
			{
				const FRow* Tunnel = FindRow(Portal.Other);
				if (!Tunnel || Tunnel->bRoom || !HasFinish(*Tunnel, 0x08000110) || !HasFinish(*Tunnel, CaveRampFinish)) { continue; }
				if (!Tunnel->Portals.ContainsByPredicate([&Room](const FPortalRow& Back) { return Back.Other == Room.Cell; })) { continue; }
				if (!Slopes.Contains(Tunnel->Cell))
				{
					if (!Tunnel->Faces.ContainsByPredicate([](const FFace& F)
					{
						return F.Finish == CaveRampFinish && F.Normal.Z > .9999 && std::fabs(F.Distance) < .001;
					}))
					{
						continue;
					}
					if (!Tunnel->Faces.ContainsByPredicate([](const FFace& F)
					{
						return (F.Finish == 0x08000111 || F.Finish == CaveRampRoofFinish) && F.Normal.Z < -.9999 && std::fabs(F.Distance + 3.75) < .001;
					}))
					{
						continue;
					}
				}
				if (!Portal.bHasBounds) { OutError = TEXT("entrance portal without bounds"); return false; }
				double Low[3] = {INFINITY, INFINITY, INFINITY};
				double High[3] = {-INFINITY, -INFINITY, -INFINITY};
				bool bFirst = true;
				for (const double X : {Portal.Min.X, Portal.Max.X})
				{
					for (const double Y : {Portal.Min.Y, Portal.Max.Y})
					{
						for (const double Z : {Portal.Min.Z, Portal.Max.Z})
						{
							const FVector Point = YawPoint(FVector(X * 100, -Y * 100, Z * 100), -Yaw);
							for (int32 Axis = 0; Axis < 3; ++Axis)
							{
								Low[Axis] = bFirst ? Point[Axis] : Min(Low[Axis], Point[Axis]);
								High[Axis] = bFirst ? Point[Axis] : Max(High[Axis], Point[Axis]);
							}
							bFirst = false;
						}
					}
				}
				const double Expected[2][3] = {{-500., -233.928, 300.}, {-500., 233.928, 375.}};
				double Apart = 0.0;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Apart = Max(Apart, std::fabs(Low[Axis] - Expected[0][Axis]));
				}
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Apart = Max(Apart, std::fabs(High[Axis] - Expected[1][Axis]));
				}
				if (Apart < .2) { Matches.Add(Tunnel); }
			}
			if (Matches.Num() > 1) { OutError = TEXT("Ambiguous reciprocal tunnel at a gallery entrance"); return false; }
			if (Matches.Num() == 1) { OutMatches.Add({&Room, Matches[0], Yaw}); }
		}
	}
	return true;
}

// entrance.throat_transform: a donor canopy point in the tunnel's reflected UE local frame.
static FVector ThroatPoint(const FEntrance& Match, const FVector& Point)
{
	// The accepted arm ceiling starts at +500, in a frame one tile out.
	const FPythonQuat Turn = SpineRotation(Match.Tunnel->Rotation);
	const FPythonQuat Inverse{Turn.W, -Turn.X, -Turn.Y, -Turn.Z};
	const FVector Origin = WorldPoint(*Match.Tunnel, FVector(0.0, 0.0, 0.0));
	const FVector Position = WorldPoint(*Match.Room, YawPoint(FVector(-1000. + Point.Y, -Point.X, Point.Z), Match.Yaw));
	FVector Result{ForceInit};
	Rotate(SubtractPoints(Position, Origin), Inverse, Result);
	return Result;
}

bool CanopyFits(const FEntrance& Match, TConstArrayView<FVector> Corners)
{
	const FRow& Tunnel = *Match.Tunnel;
	for (const FVector& Corner : Corners)
	{
		const FVector Point = ThroatPoint(Match, Corner);
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			if (!(Tunnel.Low[Axis] * 100 - .2 <= Point[Axis] && Point[Axis] <= Tunnel.High[Axis] * 100 + .2)) { return false; }
		}
	}
	return true;
}

bool FitPorts(FOwners& Owners, TConstArrayView<FEntrance> Matches, TConstArrayView<FMesh> Jambs, TConstArrayView<FMesh> Canopy,
	FString& OutError, TConstArrayView<uint32> Slopes)
{
	for (const FEntrance& Match : Matches)
	{
		FOwner* Owner = Owners.Find(Match.Room->Cell);
		if (!Owner) { OutError = TEXT("entrance room has no owner"); return false; }
		FLevels Levels;
		for (const FMesh& Level : Jambs) { Levels.Add(Converted(Level, [&](const FVector& Point) { return YawPoint(Point, Match.Yaw); })); }
		Owner->Spines.Set(TEXT("jambs"), MoveTemp(Levels));
		const FRow& Tunnel = *Match.Tunnel;
		const FFace* Floor = Slopes.Contains(Tunnel.Cell)
			? Tunnel.Faces.FindByPredicate([](const FFace& Face) { return Face.Finish == CaveRampFinish; }) : nullptr;
		const auto Throat = [&](const FVector& Point)
		{
			FVector Result = ThroatPoint(Match, Point);
			if (Floor)
			{
				// The flat donor is at the room elevation. Follow the measured
				// slope from that lip, in the tunnel's reflected UE local frame.
				const FVector& Normal = Floor->Normal;
				Result.Z = Point.Z + (100 * Floor->Distance - Normal.X * Result.X + Normal.Y * Result.Y) / Normal.Z;
			}
			return Result;
		};
		FLevels Throats;
		for (const FMesh& Level : Canopy) { Throats.Add(Converted(Level, Throat)); }
		for (const FMesh& Level : Throats)
		{
			for (const FVector& Point : Level.Vertices)
			{
				for (int32 Axis = 0; Axis < 2; ++Axis)
				{
					if (Point[Axis] < Tunnel.Low[Axis] * 100 - .2 || Point[Axis] > Tunnel.High[Axis] * 100 + .2)
					{
						OutError = TEXT("The accepted ceiling continuation leaves its adjoining tunnel");
						return false;
					}
				}
			}
		}
		FOwner* Target = Owners.Find(Tunnel.Cell);
		if (!Target)
		{
			Target = &Owners.Assign(Tunnel.Cell);
			ResetOwner(*Target, Tunnel);
		}
		Target->Spines.Set(TEXT("throat"), MoveTemp(Throats));
	}
	return true;
}

bool GalleryDonor(const FFitInputs& Inputs, TArray<FMesh>& OutJambs, TArray<FMesh>& OutCanopy, FString& OutError)
{
	TArray<FMesh> Mouth;
	OutJambs.Reset();
	if (!RecipeLevels(*Inputs.Recipe, TEXT("mesh/gallery/MouthB"), Mouth) || !RecipeLevels(*Inputs.Recipe, TEXT("mesh/gallery/CeilingB"), OutCanopy))
	{
		OutError = TEXT("gallery donor missing from the recipe");
		return false;
	}
	for (const FMesh& Level : Mouth)
	{
		if (!Risers(Level, OutJambs.AddDefaulted_GetRef())) { OutError = TEXT("Expected two complete original gallery jamb risers"); return false; }
	}
	return true;
}

bool FitEntrances(FOwners& Owners, TConstArrayView<FRow> Rows, const FFitInputs& Inputs, FString& OutError, TConstArrayView<uint32> Slopes)
{
	TArray<FEntrance> Matches;
	if (!Entrances(Rows, Slopes, Matches, OutError)) { return false; }
	if (Matches.IsEmpty()) { return true; }
	TArray<FMesh> Jambs;
	TArray<FMesh> Canopy;
	return GalleryDonor(Inputs, Jambs, Canopy, OutError) && FitPorts(Owners, Matches, Jambs, Canopy, OutError, Slopes);
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
