#include "AcOlthoiWideRoomGeneratorFit.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorTube.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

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
using AcOlthoiGeneratorMath::Modulo;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::RoundTo;
using AcOlthoiGeneratorMath::Median;
using AcOlthoiGeneratorMath::Power;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Cos;
using AcOlthoiGeneratorMath::Exp;

FLevels* FNamedLevels::Find(const FString& Name)
{
	for (TPair<FString, FLevels>& Item : Items) { if (Item.Key == Name) { return &Item.Value; } }
	return nullptr;
}

const FLevels* FNamedLevels::Find(const FString& Name) const
{
	for (const TPair<FString, FLevels>& Item : Items) { if (Item.Key == Name) { return &Item.Value; } }
	return nullptr;
}

FLevels& FNamedLevels::FindOrAdd(const FString& Name)
{
	if (FLevels* Found = Find(Name)) { return *Found; }
	FLevels Levels;
	Levels.SetNum(4);
	return Items.Emplace_GetRef(Name, MoveTemp(Levels)).Value;
}

void FNamedLevels::Set(const FString& Name, FLevels Levels)
{
	if (FLevels* Found = Find(Name)) { *Found = MoveTemp(Levels); return; }
	Items.Emplace(Name, MoveTemp(Levels));
}

void FNamedLevels::Remove(const FString& Name)
{
	Items.RemoveAll([&Name](const TPair<FString, FLevels>& Item) { return Item.Key == Name; });
}

FOwner* FOwners::Find(uint32 Cell)
{
	for (const TUniquePtr<FOwner>& Item : Items) { if (Item->Cell == Cell) { return Item.Get(); } }
	return nullptr;
}

const FOwner* FOwners::Find(uint32 Cell) const
{
	for (const TUniquePtr<FOwner>& Item : Items) { if (Item->Cell == Cell) { return Item.Get(); } }
	return nullptr;
}

FOwner& FOwners::Assign(uint32 Cell)
{
	for (TUniquePtr<FOwner>& Item : Items)
	{
		if (Item->Cell == Cell)
		{
			Item = MakeUnique<FOwner>();
			Item->Cell = Cell;
			return *Item;
		}
	}
	FOwner& Owner = *Items.Add_GetRef(MakeUnique<FOwner>());
	Owner.Cell = Cell;
	return Owner;
}

void ResetOwner(FOwner& Owner, const FRow& Row)
{
	Owner.Shape = Row.Shape;
	Owner.Position = Row.Position;
	Owner.Rotation = Row.Rotation;
	Owner.Low = Row.Low;
	Owner.High = Row.High;
}

bool Unit(const FVector& Vector, FVector& OutUnit)
{
	const double Length = std::sqrt(Dot(Vector, Vector));
	if (Length < 1e-9) { return false; }
	OutUnit = FVector(Vector.X / Length, Vector.Y / Length, Vector.Z / Length);
	return true;
}

FPythonQuat SpineRotation(const FPythonQuat& Rotation)
{
	return {Rotation.W, -Rotation.X, Rotation.Y, -Rotation.Z};
}

static FPythonQuat Inverse(const FPythonQuat& Rotation)
{
	return {Rotation.W, -Rotation.X, -Rotation.Y, -Rotation.Z};
}

FVector WorldPoint(const FVector& Position, const FPythonQuat& Rotation, const FVector& Point)
{
	FVector Rotated{ForceInit};
	Rotate(Point, SpineRotation(Rotation), Rotated);
	return AddPoints(Rotated, FVector(Position.X * 100, -Position.Y * 100, Position.Z * 100));
}

FVector FFrame::Local(const FVector& Point) const
{
	const FVector Delta = SubtractPoints(Point, Origin);
	return FVector(Dot(Delta, X), Dot(Delta, Y), Delta.Z);
}

// add(tuple(v*a for v in x), add(tuple(v*b for v in y), (0, 0, c))), the int zeros included.
static FVector Combine(const FVector& X, const FVector& Y, const FVector& Point)
{
	const FVector Inner(Y.X * Point.Y + 0.0, Y.Y * Point.Y + 0.0, Y.Z * Point.Y + Point.Z);
	return FVector(X.X * Point.X + Inner.X, X.Y * Point.X + Inner.Y, X.Z * Point.X + Inner.Z);
}

FVector FFrame::World(const FVector& Point) const
{
	return AddPoints(Origin, Combine(X, Y, Point));
}

FVector FFrame::OwnerPoint(const FVector& Position, const FPythonQuat& Rotation, const FVector& Point) const
{
	const FPythonQuat Turn = SpineRotation(Rotation);
	FVector Result{ForceInit};
	Rotate(SubtractPoints(World(Point), WorldPoint(Position, Rotation, FVector(0.0, 0.0, 0.0))), Inverse(Turn), Result);
	return Result;
}

FVector FFrame::OwnerNormal(const FOwner& Owner, const FVector& Normal) const
{
	FVector Result{ForceInit};
	Rotate(Combine(X, Y, Normal), Inverse(SpineRotation(Owner.Rotation)), Result);
	return Result;
}

bool MakeFrame(const FVector& Origin, double AxisX, double AxisY, FFrame& OutFrame)
{
	FVector Axis{ForceInit};
	if (!Unit(FVector(AxisX, AxisY, 0.0), Axis)) { return false; }
	OutFrame.Origin = Origin;
	OutFrame.X = FVector(Axis.X, Axis.Y, 0.0);
	OutFrame.Y = FVector(-OutFrame.X.Y, OutFrame.X.X, 0.0);
	OutFrame.Half[0] = OutFrame.Half[1] = 1.0;
	return true;
}

static bool HasFace(const FRow& Row, uint32 Finish)
{
	return Row.Faces.ContainsByPredicate([Finish](const FFace& Face) { return Face.Finish == Finish; });
}

static TArray<FVector> Corners(const FVector& Position, const FPythonQuat& Rotation, const FVector& Low, const FVector& High)
{
	TArray<FVector> Result;
	for (const double X : {Low.X, High.X})
	{
		for (const double Y : {Low.Y, High.Y})
		{
			for (const double Z : {Low.Z, High.Z}) { Result.Add(WorldPoint(Position, Rotation, FVector(X * 100, Y * 100, Z * 100))); }
		}
	}
	return Result;
}

bool RoomFrame(TConstArrayView<FRow> Rows, FFrame& OutFrame, FString& OutError)
{
	TArray<FVector> Points;
	TArray<double> Bases;
	for (const FRow& Row : Rows)
	{
		if (!Row.bRoom) { continue; }
		Points.Append(Corners(Row.Position, Row.Rotation, Row.Low, Row.High));
		if (HasFace(Row, GroundFinish)) { Bases.Add(Row.Position.Z * 100); }
	}
	if (Points.IsEmpty() || Bases.IsEmpty()) { OutError = TEXT("The spine audition needs a room with a floor"); return false; }
	double Centre[2] = {};
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		double Low = Points[0][Axis];
		double High = Points[0][Axis];
		for (const FVector& Point : Points)
		{
			Low = Min(Low, Point[Axis]);
			High = Max(High, Point[Axis]);
		}
		Centre[Axis] = (Low + High) * .5;
	}
	const FRow* Entry = nullptr;
	int32 Entries = 0;
	for (const FRow& Row : Rows)
	{
		if (Row.bRoom || !HasFace(Row, WallFinish)) { continue; }
		if (Row.Faces.ContainsByPredicate([](const FFace& Face) { return Face.Finish == CaveRampFinish && Face.Normal.Z > .95; }))
		{
			Entry = Entries++ ? Entry : &Row;
		}
	}
	if (Entries != 1)
	{
		OutError = TEXT("The spine audition needs one mixed hive entrance to orient its network");
		return false;
	}
	const FVector Door = WorldPoint(*Entry, FVector(0.0, 0.0, 0.0));
	FVector Axis{ForceInit};
	if (!Unit(FVector(Centre[0] - Door.X, Centre[1] - Door.Y, 0.0), Axis) ||
		!MakeFrame(FVector(Centre[0], Centre[1], Median(MoveTemp(Bases))), Axis.X, Axis.Y, OutFrame))
	{
		OutError = TEXT("Degenerate spine frame");
		return false;
	}
	for (int32 Index = 0; Index < 2; ++Index)
	{
		double Largest = std::fabs(OutFrame.Local(Points[0])[Index]);
		for (const FVector& Point : Points) { Largest = Max(Largest, std::fabs(OutFrame.Local(Point)[Index])); }
		OutFrame.Half[Index] = Largest;
	}
	return true;
}

void FSurfaces::Append(uint32 Owner, EKind Kind, const FMesh& Mesh, TFunctionRef<FVector(const FVector&)> Transform)
{
	TArray<FVector> Vertices;
	Vertices.Reserve(Mesh.Vertices.Num());
	for (const FVector& Vertex : Mesh.Vertices) { Vertices.Add(Transform(Vertex)); }
	Append(Owner, Kind, Vertices, Mesh.Triangles);
}

void FSurfaces::Append(uint32 Owner, EKind Kind, TConstArrayView<FVector> Vertices, TConstArrayView<int32> Triangles)
{
	for (int32 Offset = 0; Offset + 2 < Triangles.Num(); Offset += 3)
	{
		const FVector& A = Vertices[Triangles[Offset]];
		const FVector& B = Vertices[Triangles[Offset + 1]];
		const FVector& C = Vertices[Triangles[Offset + 2]];
		const double Denominator = (B.Y - C.Y) * (A.X - C.X) + (C.X - B.X) * (A.Y - C.Y);
		if (std::fabs(Denominator) < 1e-8) { continue; }
		FVector Normal{ForceInit};
		if (!Unit(Cross(SubtractPoints(C, A), SubtractPoints(B, A)), Normal)) { continue; }
		const FTriangle Triangle{A, B, C, Normal, Owner, Denominator};
		const int64 FirstX = static_cast<int64>(std::floor(Min(Min(A.X, B.X), C.X) / 50));
		const int64 LastX = static_cast<int64>(std::floor(Max(Max(A.X, B.X), C.X) / 50));
		const int64 FirstY = static_cast<int64>(std::floor(Min(Min(A.Y, B.Y), C.Y) / 50));
		const int64 LastY = static_cast<int64>(std::floor(Max(Max(A.Y, B.Y), C.Y) / 50));
		for (int64 X = FirstX; X <= LastX; ++X)
		{
			for (int64 Y = FirstY; Y <= LastY; ++Y) { Bins.FindOrAdd({Kind, X, Y}).Add(Triangle); }
		}
	}
}

TOptional<FHit> FSurfaces::Sample(EKind Kind, double X, double Y) const
{
	// round() keys -0.0 and 0.0 together; adding 0.0 folds the sign for the hash.
	const FCacheKey Key{Kind, RoundTo(X, 5) + 0.0, RoundTo(Y, 5) + 0.0};
	if (const TOptional<FHit>* Cached = Cache.Find(Key)) { return *Cached; }
	const double Minimum = !bMinimumHeights ? -INFINITY : Kind == EKind::Floor ? -20. : Kind == EKind::Crown ? 400. : -INFINITY;
	TOptional<FHit> Best;
	if (const TArray<FTriangle>* Bin = Bins.Find({Kind, static_cast<int64>(std::floor(X / 50)), static_cast<int64>(std::floor(Y / 50))}))
	{
		for (const FTriangle& Triangle : *Bin)
		{
			const FVector& A = Triangle.A;
			const FVector& B = Triangle.B;
			const FVector& C = Triangle.C;
			const double U = ((B.Y - C.Y) * (X - C.X) + (C.X - B.X) * (Y - C.Y)) / Triangle.Denominator;
			const double V = ((C.Y - A.Y) * (X - C.X) + (A.X - C.X) * (Y - C.Y)) / Triangle.Denominator;
			const double W = 1 - U - V;
			if (Min(Min(U, V), W) < -1e-6) { continue; }
			const double Z = U * A.Z + V * B.Z + W * C.Z;
			if (Z < Minimum) { continue; }
			// min/max keep the first of equal heights.
			if (!Best || (Kind == EKind::Crown ? Z < Best->Point.Z : Z > Best->Point.Z))
			{
				Best = FHit{FVector(X, Y, Z), Triangle.Normal, Triangle.Owner};
			}
		}
	}
	if (!Best && Fallback) { Best = Fallback->Sample(Kind, X, Y); }
	Cache.Add(Key, Best);
	return Best;
}

TArray<TPair<int64, int64>> FSurfaces::BinKeys(EKind Kind) const
{
	TArray<TPair<int64, int64>> Result;
	for (const TPair<FBinKey, TArray<FTriangle>>& Bin : Bins)
	{
		if (Bin.Key.Kind == Kind) { Result.Emplace(Bin.Key.X, Bin.Key.Y); }
	}
	return Result;
}

namespace Section
{
FVector2D Curve(TConstArrayView<FVector2D> Controls, double T)
{
	const int32 Last = Controls.Num() - 1;
	const double Position = Min(static_cast<double>(Last) - 1e-9, Max(0., T) * Last);
	const int32 Index = static_cast<int32>(Position);
	const double U = Position - Index;
	const FVector2D& A = Controls[FMath::Max(0, Index - 1)];
	const FVector2D& B = Controls[Index];
	const FVector2D& C = Controls[Index + 1];
	const FVector2D& D = Controls[FMath::Min(Last, Index + 2)];
	const auto Blend = [U](double P0, double P1, double P2, double P3)
	{
		return .5 * (2 * P1 + (-P0 + P2) * U + (2 * P0 - 5 * P1 + 4 * P2 - P3) * U * U + (-P0 + 3 * P1 - 3 * P2 + P3) * U * U * U);
	};
	return FVector2D(Blend(A.X, B.X, C.X, D.X), Blend(A.Y, B.Y, C.Y, D.Y));
}

FVector Curve3(TConstArrayView<FVector> Controls, double T)
{
	const int32 Last = Controls.Num() - 1;
	const double Position = Min(static_cast<double>(Last) - 1e-9, Max(0., T) * Last);
	const int32 Index = static_cast<int32>(Position);
	const double U = Position - Index;
	const FVector& A = Controls[FMath::Max(0, Index - 1)];
	const FVector& B = Controls[Index];
	const FVector& C = Controls[Index + 1];
	const FVector& D = Controls[FMath::Min(Last, Index + 2)];
	const auto Blend = [U](double P0, double P1, double P2, double P3)
	{
		return .5 * (2 * P1 + (-P0 + P2) * U + (2 * P0 - 5 * P1 + 4 * P2 - P3) * U * U + (-P0 + 3 * P1 - 3 * P2 + P3) * U * U * U);
	};
	return FVector(Blend(A.X, B.X, C.X, D.X), Blend(A.Y, B.Y, C.Y, D.Y), Blend(A.Z, B.Z, C.Z, D.Z));
}

FVector RampCurve(TConstArrayView<FVector> Controls, double T)
{
	TArray<FVector> Points(Controls.GetData(), Controls.Num());
	while (Points.Num() > 1)
	{
		TArray<FVector> Next;
		for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
		{
			const FVector& P = Points[Index];
			const FVector& Q = Points[Index + 1];
			Next.Emplace(P.X * (1. - T) + Q.X * T, P.Y * (1. - T) + Q.Y * T, P.Z * (1. - T) + Q.Z * T);
		}
		Points = MoveTemp(Next);
	}
	return Points[0];
}

void Sample(double Radius, double Distance, double Angle, double Seed, double Fade, double& OutAcross, double& OutOutward,
	FVector4& OutColour)
{
	const double Crest = Cos(Angle);
	const double Across = Sin(Angle);
	const double Swell = 1. + .055 * Sin(Distance * .031 + Seed) + .025 * Sin(Distance * .079 + Seed * 1.7);
	const double R = Radius * (.18 + .82 * Fade) * Swell;
	const double Lip = Exp(-Power((Modulo(Distance / 24. + Across * .15, 1.) - .78) / .12, 2));
	OutAcross = R * Across;
	OutOutward = R * (.55 * Crest - .20) + Max(0., Crest) * Lip * 2.5 - 1.2 - 8 * (1 - Fade);
	OutColour = FVector4(Max(0., Crest), .12, 1., 1.);
}
}

double FFitInputs::Relief(ERole Role, double U, double V) const
{
	const int32 Index = Role == ERole::Floor ? 0 : Role == ERole::Crown ? 1 : 2;
	return Reliefs[Index] ? Reliefs[Index]->Sample(U, V) : 0.0;
}

bool FFitInputs::Load(const FAcOlthoiWideRoomRecipe& InRecipe)
{
	Recipe = &InRecipe;
	TSharedPtr<FJsonObject> Modules;
	const TSharedPtr<FJsonObject>* Found = nullptr;
	if (!ReadJson(InRecipe, TEXT("json/network"), Network) || !ReadJson(InRecipe, TEXT("json/modules"), Modules) ||
		!Modules->TryGetObjectField(TEXT("groups"), Found))
	{
		return false;
	}
	Groups = *Found;
	const TCHAR* Names[3] = {TEXT("relief/floor"), TEXT("relief/crown"), TEXT("relief/wall")};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Reliefs[Index] = InRecipe.FindRelief(Names[Index]);
		if (!Reliefs[Index]) { return false; }
	}
	return true;
}

bool ReadJson(const FAcOlthoiWideRoomRecipe& Recipe, const FString& Name, TSharedPtr<FJsonObject>& OutObject)
{
	const TSharedPtr<const FString> Text = Recipe.FindJson(Name);
	return Text && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(*Text), OutObject) && OutObject;
}

FMesh RecipeMesh(const FAcOlthoiWideRoomRecipe::FLevel& Level)
{
	FMesh Mesh;
	if (const FAcOlthoiWideRoomRecipe::FChannel* Channel = Level.Find(TEXT("vertices")))
	{
		for (int32 At = 0; At + 2 < Channel->Values.Num(); At += 3)
		{
			Mesh.Vertices.Emplace(Channel->Values[At], Channel->Values[At + 1], Channel->Values[At + 2]);
		}
	}
	if (const FAcOlthoiWideRoomRecipe::FChannel* Channel = Level.Find(TEXT("uvs")))
	{
		for (int32 At = 0; At + 1 < Channel->Values.Num(); At += 2) { Mesh.Uvs.Emplace(Channel->Values[At], Channel->Values[At + 1]); }
	}
	if (const FAcOlthoiWideRoomRecipe::FChannel* Channel = Level.Find(TEXT("colors")))
	{
		for (int32 At = 0; At + 3 < Channel->Values.Num(); At += 4)
		{
			Mesh.Colors.Emplace(Channel->Values[At], Channel->Values[At + 1], Channel->Values[At + 2], Channel->Values[At + 3]);
		}
	}
	if (const FAcOlthoiWideRoomRecipe::FChannel* Channel = Level.Find(TEXT("triangles")))
	{
		for (const uint32 Index : Channel->Indices) { Mesh.Triangles.Add(static_cast<int32>(Index)); }
	}
	return Mesh;
}

bool RecipeLevels(const FAcOlthoiWideRoomRecipe& Recipe, const FString& Name, TArray<FMesh>& OutLevels)
{
	OutLevels.Reset();
	const TSharedPtr<const TArray<FAcOlthoiWideRoomRecipe::FLevel>> Levels = Recipe.FindLevels(Name);
	if (!Levels) { return false; }
	for (const FAcOlthoiWideRoomRecipe::FLevel& Level : *Levels) { OutLevels.Add(RecipeMesh(Level)); }
	return true;
}

TArray<double> Numbers(const FJsonObject& Object, const TCHAR* Field)
{
	TArray<double> Result;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Object.TryGetArrayField(Field, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values) { Result.Add(Value->AsNumber()); }
	}
	return Result;
}

FVector2D Point2(const TSharedPtr<FJsonValue>& Value)
{
	const TArray<TSharedPtr<FJsonValue>>& Pair = Value->AsArray();
	return FVector2D(Pair[0]->AsNumber(), Pair[1]->AsNumber());
}

TArray<int32> RingIndices(int32 Start, int32 End, int32 Level)
{
	const int32 Step = 1 << Level;
	TArray<int32> Result{Start};
	for (int32 Index = Start + Step; Index < End; Index += Step) { Result.Add(Index); }
	Result.Add(End);
	return Result;
}

void AppendTubeFaces(FMesh& Mesh, int32 Offset, int32 RingCount, int32 Sides)
{
	for (int32 Ring = 0; Ring + 1 < RingCount; ++Ring)
	{
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const int32 A = Offset + Ring * Sides + Side;
			const int32 D = Offset + Ring * Sides + (Side + 1) % Sides;
			const int32 B = A + Sides;
			const int32 C = D + Sides;
			// Clockwise outward faces in UE, for both upward and downward seating.
			Mesh.Triangles.Append({A, C, B, A, D, C});
		}
	}
}

void AppendTubeCaps(FMesh& Mesh, int32 Offset, int32 RingCount, int32 Sides, TFunctionRef<FVector2D(int32 Ring)> CapUv)
{
	for (const int32 Ring : {0, RingCount - 1})
	{
		const int32 First = Offset + Ring * Sides;
		const int32 Middle = Mesh.Vertices.Num();
		double Centre[3] = {};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			TArray<double, TInlineAllocator<18>> Values;
			for (int32 Side = 0; Side < Sides; ++Side) { Values.Add(Mesh.Vertices[First + Side][Axis]); }
			Centre[Axis] = Sum(Values) / Sides;
		}
		const FVector2D Uv = CapUv(Ring);
		Mesh.Vertices.Emplace(Centre[0], Centre[1], Centre[2]);
		Mesh.Uvs.Add(Uv);
		Mesh.Colors.Emplace(0., .12, 1., 1.);
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const int32 A = First + Side;
			const int32 B = First + (Side + 1) % Sides;
			if (Ring == 0) { Mesh.Triangles.Append({Middle, B, A}); }
			else { Mesh.Triangles.Append({Middle, A, B}); }
		}
	}
}

TArray<int32> Reversed(TConstArrayView<int32> Triangles)
{
	TArray<int32> Result;
	Result.Reserve(Triangles.Num());
	for (int32 At = 0; At + 2 < Triangles.Num(); At += 3) { Result.Append({Triangles[At], Triangles[At + 2], Triangles[At + 1]}); }
	return Result;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
