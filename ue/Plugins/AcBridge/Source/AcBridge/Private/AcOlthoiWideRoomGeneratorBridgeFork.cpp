#include "AcOlthoiWideRoomGeneratorBridgeFork.h"

#include "AcOlthoiWideRoomGeneratorDressing.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorSpine.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Cos;
using AcOlthoiGeneratorMath::Cross;
using AcOlthoiGeneratorMath::Distance2;
using AcOlthoiGeneratorMath::Distance3;
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Exp;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Modulo;
using AcOlthoiGeneratorMath::Pi;
using AcOlthoiGeneratorMath::Power;
using AcOlthoiGeneratorMath::RoundTo;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Tau;

static const FVector ForkDown(0.0, 0.0, -1.0);

const FBridgeRow* FindBridgeRow(TConstArrayView<FBridgeRow> Rows, uint32 Cell)
{
	for (const FBridgeRow& Row : Rows) { if (Row.Row->Cell == Cell) { return &Row; } }
	return nullptr;
}

const FBridgeCarrier* FindCarrier(TConstArrayView<FBridgeCarrier> Carriers, uint32 Seed, uint32 Span)
{
	for (const FBridgeCarrier& Carrier : Carriers) { if (Carrier.Seed == Seed && Carrier.Span == Span) { return &Carrier; } }
	return nullptr;
}

const uint32* FindPair(const FCellPairs& Pairs, uint32 Key)
{
	for (const TPair<uint32, uint32>& Pair : Pairs) { if (Pair.Key == Key) { return &Pair.Value; } }
	return nullptr;
}

FFrame BridgeWorld()
{
	FFrame World;
	MakeFrame(FVector(0.0, 0.0, 0.0), 1.0, 0.0, World);
	return World;
}

FVector BridgePos(const FRow& Row)
{
	return WorldPoint(Row, FVector(0.0, 0.0, 0.0));
}

bool BridgePath(TConstArrayView<FVector> Controls, TArray<FVector>& OutPoints, FString& OutError)
{
	OutPoints.Reset();
	TArray<double> Lengths;
	for (int32 Index = 0; Index + 1 < Controls.Num(); ++Index) { Lengths.Add(Distance3(Controls[Index], Controls[Index + 1])); }
	const double Count = std::ceil(Sum(Lengths) / 11.0);
	if (!(Count >= 1.0)) { OutError = TEXT("Degenerate bridge path"); return false; }
	const int32 Steps = static_cast<int32>(Count);
	for (int32 Index = 0; Index <= Steps; ++Index) { OutPoints.Add(Section::Curve3(Controls, static_cast<double>(Index) / Steps)); }
	return true;
}

void BridgeOrgan(FOwner& Owner, const FVector& Point, const FVector& Normal, double Scale, double Power, double Reach,
	const FVector& Colour, double Offset)
{
	const FFrame World = BridgeWorld();
	FSpineLight& Light = Owner.SpineLights.AddDefaulted_GetRef();
	Light.Point = World.OwnerPoint(Owner, Point);
	Light.Normal = World.OwnerNormal(Owner, Normal);
	Light.Scale = Scale;
	Light.Power = Power;
	Light.Reach = Reach;
	Light.Colour = Colour;
	Light.EmitterOffset = Offset;
	Light.Falloff = 1.6;
}

bool DescribeBridgeRow(const FRow& Row, bool bMapSide, TArray<FPatch>& OutPatches, FString& OutError)
{
	FRow Mapped = Row;
	if (bMapSide)
	{
		for (uint32& Surface : Mapped.Surfaces) { if (Surface == BridgeSideFinish) { Surface = WallFinish; } }
	}
	return Describe(MakeArrayView(&Mapped, 1), {}, OutPatches, OutError);
}

static bool UnitOf(const FVector& Vector, FVector& OutUnit, FString& OutError)
{
	if (Unit(Vector, OutUnit)) { return true; }
	OutError = TEXT("Degenerate spine frame");
	return false;
}

// Python's (column % 2) for a negative column.
static int32 FloorModulo(int32 Value, int32 Divisor)
{
	const int32 Remainder = Value % Divisor;
	return Remainder < 0 ? Remainder + Divisor : Remainder;
}

// scutes.tile: one overlapping shell plate as (across, up, depth) triangles in centimetres, three corners each.
static void Tile(int32 Column, int32 Course, int32 Side, int32 Level, TArray<FVector>& OutCorners)
{
	static const int32 Sizes[4][2] = {{12, 14}, {8, 10}, {6, 7}, {4, 4}};
	const int32 Across = Sizes[Level][0];
	const int32 High = Sizes[Level][1];
	const double Phase = Column * 1.71 + Course * 2.43;
	const double Cx = static_cast<double>(Column * 132) + 14 * Sin(Phase);
	const double Cz = static_cast<double>(Course * 248 + 107 * FloorModulo(Column, 2)) + 24 * Cos(Phase * 0.8);
	const double Length = 334 + 32 * Sin(Phase * 0.87);
	const double Width = 99 + 14 * Cos(Phase);
	TArray<FVector> Points;
	for (int32 J = 0; J <= High; ++J)
	{
		const double T = static_cast<double>(J) / High;
		// A tapered lower tongue and broad, overhanging shoulder at the top.
		const double Arch = Sin(Pi * T);
		const double Span = 0.025 + 0.975 * Power(Arch, 0.72) * (0.60 + 0.73 * T);
		const double Hook = Side * ((130 + 26 * Sin(Phase)) * (T - 0.45) + 22 * Arch);
		for (int32 I = 0; I <= Across; ++I)
		{
			const double Q = static_cast<double>(2 * I) / Across - 1;
			const double S = Cx + Hook + Q * Width * Span;
			const double Z = Cz + Length * T + (19 * (1 - Q * Q) + 7 * Q * Side) * Arch;
			const double Shoulder = (1 - Q * Q) * Power(Arch, 0.62);
			const double Keel = Exp(-Power((Q - 0.14 * Sin(5 * T + Phase)) / 0.23, 2));
			const double Flutes = Power(0.5 + 0.5 * Cos(17 * Q + 3 * Sin(4 * T + Phase)), 3);
			const double Lip = 7 * Exp(-Power((T - 0.76) / 0.14, 2));
			const double Depth = 0.4 + Shoulder * (14 + 13 * Keel + 7 * Flutes + Lip);
			Points.Emplace(S, Z, Depth);
		}
	}
	OutCorners.Reset();
	for (int32 J = 0; J < High; ++J)
	{
		for (int32 I = 0; I < Across; ++I)
		{
			const int32 A = J * (Across + 1) + I;
			const int32 B = A + Across + 1;
			OutCorners.Append({Points[A], Points[A + 1], Points[B + 1], Points[A], Points[B + 1], Points[B]});
		}
	}
}

namespace
{
	/** A (round(x, n), round(y, n), ...) dict key, -0.0 folded into 0.0 as Python's equality does. */
	template <int32 Count>
	struct FRoundedKey
	{
		double Values[Count] = {};
		bool operator==(const FRoundedKey& Other) const
		{
			for (int32 Index = 0; Index < Count; ++Index) { if (Values[Index] != Other.Values[Index]) { return false; } }
			return true;
		}
		friend uint32 GetTypeHash(const FRoundedKey& Key)
		{
			uint32 Hash = 0;
			for (int32 Index = 0; Index < Count; ++Index) { Hash = HashCombine(Hash, ::GetTypeHash(Key.Values[Index])); }
			return Hash;
		}
	};
}

// fit_bridge.clipped_plates: the shell plates of one level clipped to each upright wall patch, in the cell's frame.
static FMesh ClippedPlates(TConstArrayView<FPatch> Patches, const FVector& Corner, int32 Level)
{
	FMesh Mesh;
	TArray<FVector> Corners;
	for (const FPatch& Patch : Patches)
	{
		const FVector& N = Patch.Normal;
		const FVector& U = Patch.U;
		const FVector& V = Patch.V;
		if (Patch.Role != ERole::Wall || std::fabs(N.Z) > 0.001) { continue; }
		const TArray<FVector2D>& Border = Patch.Outline;
		const FVector Center = Patch.World(FVector(0.0, 0.0, 0.0));
		FVector WorldU{ForceInit};
		Rotate(U, Patch.Rotation, WorldU);
		const int32 Side = Dot(FVector(WorldU.X, -WorldU.Y, 0.0), FVector(Center.X - Corner.X, -Center.Y - Corner.Y, 0.0)) > 0 ? 1 : -1;
		double XMin = Border[0].X, XMax = Border[0].X, ZMin = Border[0].Y, ZMax = Border[0].Y;
		for (const FVector2D& Point : Border)
		{
			XMin = Min(XMin, Point.X);
			XMax = Max(XMax, Point.X);
			ZMin = Min(ZMin, Point.Y);
			ZMax = Max(ZMax, Point.Y);
		}
		const int32 LastColumn = static_cast<int32>(std::ceil((XMax + 200) / 132));
		const int32 LastCourse = static_cast<int32>(std::ceil((ZMax + 25) / 248));
		for (int32 Column = static_cast<int32>(std::floor((XMin - 200) / 132)); Column <= LastColumn; ++Column)
		{
			for (int32 Course = static_cast<int32>(std::floor((ZMin - 440) / 248)); Course <= LastCourse; ++Course)
			{
				TMap<FRoundedKey<2>, int32> Shared;
				Tile(Column, Course, Side, Level, Corners);
				for (int32 At = 0; At + 2 < Corners.Num(); At += 3)
				{
					const FVector& A = Corners[At];
					const FVector& B = Corners[At + 1];
					const FVector& C = Corners[At + 2];
					if (Max(Max(A.X, B.X), C.X) < XMin || Min(Min(A.X, B.X), C.X) > XMax || Max(Max(A.Y, B.Y), C.Y) < ZMin
						|| Min(Min(A.Y, B.Y), C.Y) > ZMax)
					{
						continue;
					}
					const TArray<FVector2D> Xy{FVector2D(A.X, A.Y), FVector2D(B.X, B.Y), FVector2D(C.X, C.Y)};
					const TArray<FVector2D> Polygon = Clip(Xy, Border);
					const double Det = 2 * Area(Xy);
					if (Polygon.Num() < 3 || Area(Polygon) < 0.01 || Det < 0.001) { continue; }
					TArray<int32> Index;
					for (const FVector2D& Point : Polygon)
					{
						const double X = Point.X;
						const double Y = Point.Y;
						const double S = ((X - A.X) * (C.Y - A.Y) - (Y - A.Y) * (C.X - A.X)) / Det;
						const double T = ((B.X - A.X) * (Y - A.Y) - (B.Y - A.Y) * (X - A.X)) / Det;
						const double H = A.Z + S * (B.Z - A.Z) + T * (C.Z - A.Z);
						const FRoundedKey<2> Key{{RoundTo(X, 3) + 0.0, RoundTo(Y, 3) + 0.0}};
						if (!Shared.Contains(Key))
						{
							const double Height = 100 * Patch.Distance + H;
							const FVector Q(Height * N.X + X * U.X + Y * V.X, Height * N.Y + X * U.Y + Y * V.Y, Height * N.Z + X * U.Z + Y * V.Z);
							Shared.Add(Key, Mesh.Vertices.Num());
							Mesh.Vertices.Emplace(Q.X, -Q.Y, Q.Z);
							Mesh.Uvs.Emplace(0.5 + (X - Column * 132.0) / 460.0 + 0.17 * Sin(Column),
								0.25 - (Y - Course * 248.0) / 310.0 + 0.12 * Cos(Course));
							Mesh.Colors.Emplace(0.6, 0.35 + 0.15 * Sin(Column + Course), 0.4, 1.0);
						}
						Index.Add(Shared[Key]);
					}
					for (int32 I = 1; I < Index.Num() - 1; ++I)
					{
						if (Index[0] != Index[I] && Index[I] != Index[I + 1] && Index[0] != Index[I + 1])
						{
							Mesh.Triangles.Append({Index[0], Index[I], Index[I + 1]});
						}
					}
				}
			}
		}
	}
	return Mesh;
}

bool SkinBridge(FOwners& Owners, TConstArrayView<FBridgeRow> Rows, const FVector& Corner, const FFitInputs& Inputs,
	const TSet<uint32>* Only, FString& OutError)
{
	// The two-finish landing, the pit, and the upright bridge returns have
	// independent source shells. Map C8 only on a verified bridge bay.
	TArray<TPair<uint32, TArray<FPatch>>> Patches;
	for (const FBridgeRow& Row : Rows)
	{
		if (Row.Kind == EBridgeKind::Roof) { continue; }
		TArray<FPatch>& Described = Patches.Emplace_GetRef(Row.Row->Cell, TArray<FPatch>()).Value;
		if (!DescribeBridgeRow(*Row.Row, Row.Kind == EBridgeKind::Span, Described, OutError)) { return false; }
	}
	TArray<const FPatch*> All;
	for (const TPair<uint32, TArray<FPatch>>& Item : Patches)
	{
		for (const FPatch& Patch : Item.Value) { All.Add(&Patch); }
	}
	const auto Sample = [&Inputs](ERole Role, double U, double V) { return Inputs.Relief(Role, U, V); };
	static const TPair<ERole, const TCHAR*> Roles[2] = {{ERole::Wall, TEXT("wall")}, {ERole::Floor, TEXT("floor")}};
	for (const TPair<uint32, TArray<FPatch>>& Item : Patches)
	{
		if (Only && !Only->Contains(Item.Key)) { continue; }
		FOwner* Owner = Owners.Find(Item.Key);
		if (!Owner) { OutError = TEXT("bridge owner missing"); return false; }
		for (const TPair<ERole, const TCHAR*>& Role : Roles)
		{
			TArray<const FPatch*> Batch;
			TArray<TArray<bool>> Edges;
			for (const FPatch& Patch : Item.Value)
			{
				if (Patch.Role != Role.Key) { continue; }
				Batch.Add(&Patch);
				Edges.Add(ExposedEdges(Patch, All));
			}
			if (Batch.IsEmpty()) { continue; }
			FLevels Levels;
			for (const double Step : {32.0, 52.0, 85.0, 145.0})
			{
				TArray<FMesh> Parts;
				for (int32 Index = 0; Index < Batch.Num(); ++Index) { Parts.Add(Build(*Batch[Index], Step, Sample, Edges[Index])); }
				Levels.Add(Combine(Parts));
			}
			Owner->Groups.Set(Role.Value, MoveTemp(Levels));
		}
		if (Owner->Groups.Contains(TEXT("wall")))
		{
			FLevels Plates;
			for (int32 Level = 0; Level < 4; ++Level) { Plates.Add(ClippedPlates(Item.Value, Corner, Level)); }
			if (Plates.ContainsByPredicate([](const FMesh& Mesh) { return Mesh.Triangles.IsEmpty(); }))
			{
				OutError = TEXT("No supported wall plate at one or more detail levels");
				return false;
			}
			// rec["spines"] = {...}: the plates replace any spines.
			Owner->Spines = FNamedLevels();
			Owner->Spines.Set(TEXT("ramp_wall_scutes"), MoveTemp(Plates));
		}
	}
	return true;
}

// mantle.section: the lateral and outward offsets and the thickness of a swept shell at (T, Angle).
static void BladeSection(double T, double Angle, double Width, double Relief, double Phase, bool bLamella, double& OutAcross,
	double& OutDepth, double& OutCore)
{
	const double Arch = Max(0.0, Sin(Pi * T));
	const double Side = Cos(Angle);
	const double Face = Sin(Angle);
	// Long plates overlap like shingles. Gill tips narrow as they curl down.
	double Envelope = Power(Arch, bLamella ? 0.62 : 0.64) * (bLamella ? 1.20 - 0.48 * T : 0.62 + 0.70 * T);
	Envelope = 0.014 + 0.986 * Envelope;
	const double Bend = Sin(Pi * T) * Sin(Phase + 2.6 * T);
	const double Lip = 0.89 + 0.11 * Sin(3.8 * T + Phase) + 0.035 * Sin(15 * T + Phase * 2) * Side;
	OutAcross = Width * Envelope * (Side * Lip + 0.16 * Bend);
	const double Keel = Exp(-Power((Side - 0.13 * Bend) / 0.18, 2));
	const double Pleat = Power(0.5 + 0.5 * Cos(16 * Side + 3.4 * Sin(4 * T + Phase) + 1.7 * T), 3);
	if (Face > 0.0) { OutDepth = Relief * Envelope * Face * (0.59 + 0.34 * Keel + 0.22 * Pleat); }
	else { OutDepth = Relief * Envelope * Face * (bLamella ? 0.55 : 0.20); }
	OutCore = Power(Max(0.0, Face), 1.8) * Power(Arch, 0.63) * (0.82 + 0.18 * Pleat);
}

using FNormalAt = TFunctionRef<bool(const FVector& Point, FVector& OutNormal, FString& OutError)>;
using FHostAt = TFunctionRef<bool(const FVector& Point, uint32& OutCell, FString& OutError)>;

// fit_bridge.add_plate: split a continuous swept blade at the same owner edges on all four LODs.
static bool AddPlate(FOwners& Owners, TConstArrayView<FVector> Controls, FNormalAt NormalAt, FHostAt HostAt, double Width,
	double Relief, double Phase, TOptional<double> BendStart, FString& OutError)
{
	const FFrame World = BridgeWorld();
	const bool bLamella = BendStart.IsSet();
	double Knots[97] = {};
	for (int32 Index = 0; Index <= 96; ++Index) { Knots[Index] = static_cast<double>(Index) / 96; }
	TArray<double> Steps;
	FVector Previous = Section::Curve3(Controls, Knots[0]);
	for (int32 Index = 1; Index <= 96; ++Index)
	{
		const FVector Point = Section::Curve3(Controls, Knots[Index]);
		Steps.Add(Distance3(Previous, Point));
		Previous = Point;
	}
	const double Length = Sum(Steps);
	TArray<uint32> Hosts;
	for (int32 Index = 0; Index < 96; ++Index)
	{
		uint32 Host = 0;
		if (!HostAt(Section::Curve3(Controls, (Knots[Index] + Knots[Index + 1]) * 0.5), Host, OutError)) { return false; }
		Hosts.Add(Host);
	}
	TArray<int32> Cuts{0};
	for (int32 Index = 1; Index < Hosts.Num(); ++Index) { if (Hosts[Index] != Hosts[Index - 1]) { Cuts.Add(Index); } }
	Cuts.Add(Hosts.Num());
	static const int32 Lods[4][2] = {{32, 24}, {24, 18}, {14, 12}, {8, 6}};
	for (int32 Cut = 0; Cut + 1 < Cuts.Num(); ++Cut)
	{
		const int32 First = Cuts[Cut];
		const int32 Last = Cuts[Cut + 1];
		FOwner* Record = Owners.Find(Hosts[First]);
		if (!Record) { OutError = TEXT("blade host outside the fork"); return false; }
		for (int32 Lod = 0; Lod < 4; ++Lod)
		{
			const int32 LongSteps = Lods[Lod][0];
			const int32 Sides = Lods[Lod][1];
			const double Start = Knots[First];
			const double End = Knots[Last];
			const int32 Count = FMath::Max(1, static_cast<int32>(std::ceil((End - Start) * LongSteps)));
			// Keep the strip touching the chitin fixed even on the coarser mesh.
			const double Pinned = bLamella ? std::ceil(*BendStart * LongSteps) / LongSteps : 0.0;
			struct FBand
			{
				const TCHAR* Name;
				int32 Low;
				int32 High;
			};
			TArray<FBand> Bands;
			if (bLamella) { Bands = {{TEXT("ramp_lamella"), 0, Sides / 2}, {TEXT("ramp_hood"), Sides / 2, Sides}}; }
			else { Bands = {{TEXT("ramp_mantle"), 0, Sides}}; }
			for (const FBand& Band : Bands)
			{
				const FString Name(Band.Name);
				FMesh& Mesh = Record->Spines.FindOrAdd(Name)[Lod];
				const int32 Base = Mesh.Vertices.Num();
				for (int32 J = 0; J <= Count; ++J)
				{
					const double T = Start + (End - Start) * J / Count;
					const double Bend = bLamella ? Max(0.0, T - Pinned) / (1.0 - Pinned) : 0.9;
					const FVector P = Section::Curve3(Controls, T);
					FVector Forward{ForceInit};
					FVector Normal{ForceInit};
					FVector Side{ForceInit};
					if (!UnitOf(SubtractPoints(Section::Curve3(Controls, Min(1.0, T + 0.0002)), Section::Curve3(Controls, Max(0.0, T - 0.0002))),
						Forward, OutError) || !NormalAt(P, Normal, OutError) || !UnitOf(Cross(Normal, Forward), Side, OutError))
					{
						return false;
					}
					const FVector Up = Cross(Forward, Side);
					for (int32 K = Band.Low; K <= Band.High; ++K)
					{
						const double Angle = Tau * K / Sides;
						double Across = 0.0;
						double Lift = 0.0;
						double Core = 0.0;
						BladeSection(T, Angle, Width, Relief, Phase, bLamella, Across, Lift, Core);
						const FVector Q(P.X + Across * Side.X + Lift * Up.X, P.Y + Across * Side.Y + Lift * Up.Y, P.Z + Across * Side.Z + Lift * Up.Z);
						Mesh.Vertices.Add(World.OwnerPoint(*Record, Q));
						if (Name == TEXT("ramp_lamella"))
						{
							Mesh.Uvs.Emplace(T, Modulo(static_cast<double>(K) / Sides, 1.0));
							Mesh.Colors.Emplace(Core, 0.15 + 0.78 * Core, Bend, Core);
						}
						else
						{
							Mesh.Uvs.Emplace(Length * T / 60.0, Across / 60.0 + 0.28 * Sin(3 * T + Phase));
							Mesh.Colors.Emplace(0.88, 0.16 + 0.30 * Core, Bend, 1.0);
						}
					}
				}
				const int32 Stride = Band.High - Band.Low + 1;
				for (int32 J = 0; J < Count; ++J)
				{
					for (int32 K = 0; K < Band.High - Band.Low; ++K)
					{
						const int32 A = Base + J * Stride + K;
						Mesh.Triangles.Append({A, A + Stride, A + Stride + 1, A, A + Stride + 1, A + 1});
					}
				}
			}
		}
	}
	return true;
}

// min(range(len(items)), key=Key): the first index with the smallest key.
template <typename KeyType>
static int32 ArgMin(int32 Count, KeyType Key)
{
	int32 Best = 0;
	double Smallest = 0.0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double Value = Key(Index);
		if (Index == 0 || Value < Smallest)
		{
			Best = Index;
			Smallest = Value;
		}
	}
	return Best;
}

namespace
{
	/** fit_fork's frame and helpers for one fork. */
	struct FFork
	{
		TConstArrayView<FBridgeRow> Rows;
		FOwners& Owners;
		FFrame World = BridgeWorld();
		FVector Origin{ForceInit};
		FVector Axes[2] = {FVector(ForceInit), FVector(ForceInit)};
		double RoofZ = 0.0;
		TArray<TPair<uint32, FVector>> Lids;

		explicit FFork(TConstArrayView<FBridgeRow> InRows, FOwners& InOwners) : Rows(InRows), Owners(InOwners) {}

		FVector At(double A, double B, double H) const
		{
			return FVector(Origin.X + Axes[0].X * A + Axes[1].X * B + 0.0, Origin.Y + Axes[0].Y * A + Axes[1].Y * B + 0.0,
				Origin.Z + Axes[0].Z * A + Axes[1].Z * B + H);
		}

		bool RoofAt(const FVector& Point, uint32& OutCell, FString& OutError) const
		{
			const int32 Nearby = ArgMin(Lids.Num(), [&](int32 Index) { return Distance2(Lids[Index].Value.X, Lids[Index].Value.Y, Point.X, Point.Y); });
			const FVector& Centre = Lids[Nearby].Value;
			if (Max(std::fabs(Point.X - Centre.X), std::fabs(Point.Y - Centre.Y)) > 501)
			{
				OutError = TEXT("No ceiling bay under the requested gill carrier");
				return false;
			}
			OutCell = Lids[Nearby].Key;
			return true;
		}

		bool Organ(uint32 Cell, const FVector& Point, const FVector& Normal, double Scale, double Power, double Reach, const FVector& Colour,
			double Offset, FString& OutError) const
		{
			FOwner* Owner = Owners.Find(Cell);
			if (!Owner) { OutError = TEXT("light organ outside the fork"); return false; }
			BridgeOrgan(*Owner, Point, Normal, Scale, Power, Reach, Colour, Offset);
			return true;
		}
	};
}

// fit_bridge.extend_wall_to_canopy: the feeder trunk from the closed back wall over the cornice to both gills.
static bool ExtendWallToCanopy(const FFork& Fork, uint32 Seed, int32 BackIndex, TConstArrayView<TArray<FHit>> Crowns, FString& OutError)
{
	const FVector& Origin = Fork.Origin;
	const double RoofZ = Fork.RoofZ;
	const FVector& Back = Fork.Axes[BackIndex];
	const auto Point = [&Fork, BackIndex](double U, double V, double H) { return BackIndex == 1 ? Fork.At(U, V, H) : Fork.At(V, U, H); };
	// Share the last stretch with the actual gill carrier, including its
	// height. The closed-pier and open-pier bridges have different crowns.
	const auto Join = [&](int32 Arm, TArray<FVector>& OutControls) -> bool
	{
		const TArray<FHit>& Route = Crowns[Arm];
		const int32 J = ArgMin(Route.Num(), [&](int32 K) { return std::fabs(Dot(SubtractPoints(Route[K].Point, Origin), Fork.Axes[Arm]) - 1000.0); });
		if (J + 8 >= Route.Num()) { OutError = TEXT("crown route too short for the feeder join"); return false; }
		OutControls.Append({Route[J].Point, Route[J + 4].Point, Route[J + 8].Point});
		return true;
	};
	// Grow out along the existing low rib before rolling over the cornice.
	// An offset of 13 cm seats the crown in the irregular ceiling relief.
	const double Trunk[16][3] = {
		{-215, -468, 164}, {-137, -467, 170}, {-38, -463, 201}, {78, -462, 258}, {182, -464, 321}, {224, -461, 402},
		{209, -460, RoofZ - 123}, {178, -445, RoofZ - 69}, {158, -409, RoofZ - 32}, {155, -342, RoofZ - 15}, {185, -242, RoofZ - 13},
		{281, -165, RoofZ - 13}, {403, -94, RoofZ - 13}, {516, 15, RoofZ - 13}, {647, 151, RoofZ - 13}, {790, 220, RoofZ - 11},
	};
	const auto Support = [&](const FVector& P, FHit& OutHit) -> bool
	{
		const double Drop = RoofZ - (P.Z - Origin.Z);
		const double Blend = Clamp01((133.0 - Drop) / 111.0);
		OutHit.Point = P;
		if (!UnitOf(FVector(Back.X * (1.0 - Blend) + ForkDown.X * Blend, Back.Y * (1.0 - Blend) + ForkDown.Y * Blend,
			Back.Z * (1.0 - Blend) + ForkDown.Z * Blend), OutHit.Normal, OutError))
		{
			return false;
		}
		OutHit.Owner = Seed;
		return Drop > 55.0 || Fork.RoofAt(P, OutHit.Owner, OutError);
	};
	const auto Route = [&](TConstArrayView<FVector> Controls, TArray<FHit>& OutHits) -> bool
	{
		TArray<FVector> Points;
		if (!BridgePath(Controls, Points, OutError)) { return false; }
		for (const FVector& P : Points)
		{
			if (!Support(P, OutHits.AddDefaulted_GetRef())) { return false; }
		}
		return true;
	};
	TArray<FVector> Controls;
	for (const double (&Station)[3] : Trunk) { Controls.Add(Point(Station[0], Station[1], Station[2])); }
	TArray<FHit> Primary;
	if (!Join(1 - BackIndex, Controls) || !Route(Controls, Primary)
		|| !EmitTube(Fork.Owners, Fork.World, Primary, TEXT("junction_feeder"), 22.0, 4.2, true, true, OutError))
	{
		return false;
	}
	// A finer branch leaves the trunk tangentially, then sweeps across the
	// other half of the ceiling to the second gill. Give the fork room to read.
	const double Secondary[11][3] = {
		{Trunk[9][0], Trunk[9][1], Trunk[9][2]}, {172, -273, RoofZ - 13}, {183, -197, RoofZ - 13}, {160, -103, RoofZ - 13},
		{79, 12, RoofZ - 13}, {5, 139, RoofZ - 13}, {-6, 270, RoofZ - 13}, {36, 435, RoofZ - 13}, {117, 591, RoofZ - 13},
		{200, 719, RoofZ - 13}, {245, 842, RoofZ - 10},
	};
	Controls.Reset();
	for (const double (&Station)[3] : Secondary) { Controls.Add(Point(Station[0], Station[1], Station[2])); }
	TArray<FHit> Branch;
	if (!Join(BackIndex, Controls) || !Route(Controls, Branch)
		|| !EmitTube(Fork.Owners, Fork.World, Branch, TEXT("junction_feeder"), 15.0, 1.4, true, true, OutError))
	{
		return false;
	}
	struct FLamp
	{
		const TArray<FHit>* Hits;
		FVector Target;
		double Scale;
		double Power;
		double Reach;
		FVector Colour;
	};
	const FLamp Lamps[2] = {
		{&Primary, Point(Trunk[4][0], Trunk[4][1], Trunk[4][2]), 0.96, 190.0, 670.0, FVector(0.70, 0.45, 0.69)},
		{&Branch, Point(Secondary[5][0], Secondary[5][1], Secondary[5][2]), 0.82, 145.0, 525.0, FVector(0.58, 0.43, 0.71)},
	};
	for (const FLamp& Lamp : Lamps)
	{
		const TArray<FHit>& Hits = *Lamp.Hits;
		const FHit& Hit = Hits[ArgMin(Hits.Num(), [&](int32 K) { return Distance3(Hits[K].Point, Lamp.Target); })];
		if (!Fork.Organ(Hit.Owner, AddPoints(Hit.Point, ScalePoint(Hit.Normal, 7.0)), Hit.Normal, Lamp.Scale, Lamp.Power, Lamp.Reach, Lamp.Colour,
			55.0, OutError))
		{
			return false;
		}
	}
	return true;
}

bool FitBridgeFork(TConstArrayView<FBridgeRow> Rows, uint32 Seed, TConstArrayView<uint32> Spans, const FCellPairs& Lids,
	const FCellPairs& Bottoms, const FCellPairs& Ends, bool bFullCorner, TArray<FBridgeCarrier>& Carriers, const FFitInputs& Inputs,
	FOwners& OutFitted, FString& OutError)
{
	FOwners Owners;
	for (const FBridgeRow& Row : Rows)
	{
		FOwner& Owner = Owners.Assign(Row.Row->Cell);
		ResetOwner(Owner, *Row.Row);
		Owner.bSanctuaryCanopy = true;
	}
	const auto RowOf = [&Rows, &OutError](uint32 Cell) -> const FRow*
	{
		const FBridgeRow* Found = FindBridgeRow(Rows, Cell);
		if (!Found) { OutError = TEXT("bridge fork row missing"); }
		return Found ? Found->Row : nullptr;
	};
	FFork Fork(Rows, Owners);
	const FRow* SeedRow = RowOf(Seed);
	const uint32* SeedLid = FindPair(Lids, Seed);
	if (!SeedRow || !SeedLid || Spans.Num() != 2) { OutError = TEXT("bridge fork incomplete"); return false; }
	Fork.Origin = BridgePos(*SeedRow);
	for (int32 Arm = 0; Arm < 2; ++Arm)
	{
		const FRow* Span = RowOf(Spans[Arm]);
		if (!Span || !UnitOf(SubtractPoints(BridgePos(*Span), Fork.Origin), Fork.Axes[Arm], OutError)) { return false; }
	}
	const FVector* Axes = Fork.Axes;
	const FVector& Origin = Fork.Origin;
	if (std::fabs(Dot(Axes[0], Axes[1])) >= 0.01 || std::fabs(Axes[0].Z) >= 0.001 || std::fabs(Axes[1].Z) >= 0.001)
	{
		OutError = TEXT("Bridge arms must be perpendicular and level");
		return false;
	}
	for (const TPair<uint32, uint32>& Lid : Lids)
	{
		const FRow* Row = RowOf(Lid.Value);
		if (!Row) { return false; }
		Fork.Lids.Emplace(Lid.Value, BridgePos(*Row));
	}
	const FVector Corner = Fork.At(500, 500, 0);
	if (!SkinBridge(Owners, Rows, Corner, Inputs, nullptr, OutError)) { return false; }
	const FRow* Lid = RowOf(*SeedLid);
	if (!Lid) { return false; }
	Fork.RoofZ = BridgePos(*Lid).Z - Origin.Z;
	const double RoofZ = Fork.RoofZ;
	const auto RoofAt = [&Fork](const FVector& Point, uint32& OutCell, FString& OutRoofError) { return Fork.RoofAt(Point, OutCell, OutRoofError); };

	// On a fork with two interior side walls their shared pier supplies the
	// vertical host. Open-sided spans keep an overhead route on the landing.
	FVector2D Start(284, 269);
	if (bFullCorner)
	{
		const double Trunk[6][3] = {{503, 491, 3}, {495, 493, 120}, {503, 489, 230}, {511, 486, RoofZ - 242}, {500, 487, RoofZ - 185},
			{492, 492, RoofZ - 150}};
		TArray<FVector> Controls;
		for (const double (&Station)[3] : Trunk) { Controls.Add(Fork.At(Station[0], Station[1], Station[2])); }
		TArray<FVector> Points;
		if (!BridgePath(Controls, Points, OutError)) { return false; }
		TArray<FHit> Hits;
		for (const FVector& P : Points)
		{
			const double H = P.Z - Origin.Z;
			const double Blend = Clamp01((H - RoofZ + 98.0) / 85.0);
			FHit& Hit = Hits.AddDefaulted_GetRef();
			Hit.Point = P;
			if (!UnitOf(FVector(-0.63 * (Axes[1].X + Axes[0].X) * (1 - Blend) + ForkDown.X * Blend, -0.63 * (Axes[1].Y + Axes[0].Y) * (1 - Blend)
				+ ForkDown.Y * Blend, -0.63 * (Axes[1].Z + Axes[0].Z) * (1 - Blend) + ForkDown.Z * Blend), Hit.Normal, OutError))
			{
				return false;
			}
			Hit.Owner = Spans[0];
			if (!(H < RoofZ - 38) && !Fork.RoofAt(P, Hit.Owner, OutError)) { return false; }
		}
		if (!EmitTube(Owners, Fork.World, Hits, TEXT("crown"), 32.0, 3.2, false, true, OutError)) { return false; }
		for (const FVector2D Seat : {FVector2D(0.39, 0.78), FVector2D(0.66, 0.61)})
		{
			const FHit& Hit = Hits[ArgMin(Hits.Num(), [&](int32 K) { return std::fabs(Hits[K].Point.Z - Origin.Z - RoofZ * Seat.X); })];
			if (!Fork.Organ(Hit.Owner, AddPoints(Hit.Point, ScalePoint(Hit.Normal, 16)), Hit.Normal, Seat.Y, 130.0, 405.0, FVector(0.72, 0.43, 0.56),
				61.0, OutError))
			{
				return false;
			}
		}
		Start = FVector2D(492, 492);
	}
	TArray<TArray<FHit>> Crowns;
	for (int32 Arm = 0; Arm < 2; ++Arm)
	{
		const uint32 Span = Spans[Arm];
		const auto Turn = [Arm](double A, double B) { return Arm == 0 ? FVector2D(A, B) : FVector2D(B, A); };
		const FVector& Along = Axes[Arm];
		const FVector& Across = Axes[1 - Arm];
		// Single-bridge corners meet an existing far landing or a solid wall.
		// Finish inside the supporting bay on both arms of that layout.
		const double RouteEnd = Bottoms.Num() == 1 ? 1440 : 1540;
		const FVector2D First = Arm == 0 ? FVector2D(462, 387) : FVector2D(448, 388);
		const double Stations[7][2] = {{First.X, First.Y}, {526, 309}, {664, 218}, {864, 143}, {1050, 102.0 + 44 * Arm}, {1288, 96.0 + 97 * Arm},
			{RouteEnd, 146.0 + 83 * Arm}};
		TArray<FVector2D> Plan{Start};
		for (const double (&Station)[2] : Stations) { Plan.Add(Turn(Station[0], Station[1])); }
		TArray<FHit>& Roof = Crowns.AddDefaulted_GetRef();
		if (bFullCorner)
		{
			const double Cambers[10][3] = {{492, 492, 150}, {518, 484, 103}, {572, 478, 58}, {650, 458, 27}, {733, 407, 10}, {817, 306, 4},
				{953, 218, 4}, {1158, 151.0 + 33 * Arm, 4}, {1402, 113.0 + 94 * Arm, 4}, {RouteEnd, 146.0 + 83 * Arm, 4}};
			TArray<FVector> Controls;
			for (const double (&Camber)[3] : Cambers)
			{
				const FVector2D Turned = Turn(Camber[0], Camber[1]);
				Controls.Add(Fork.At(Turned.X, Turned.Y, RoofZ - Camber[2]));
			}
			TArray<FVector> Points;
			if (!BridgePath(Controls, Points, OutError)) { return false; }
			for (const FVector& P : Points)
			{
				const double Drop = RoofZ - (P.Z - Origin.Z);
				const double Blend = Clamp01((68.0 - Drop) / 56.0);
				FHit& Hit = Roof.AddDefaulted_GetRef();
				Hit.Point = P;
				if (!UnitOf(FVector(-Across.X * (1 - Blend) + ForkDown.X * Blend, -Across.Y * (1 - Blend) + ForkDown.Y * Blend,
					-Across.Z * (1 - Blend) + ForkDown.Z * Blend), Hit.Normal, OutError))
				{
					return false;
				}
				Hit.Owner = Span;
				if (!(Drop > 35) && !Fork.RoofAt(P, Hit.Owner, OutError)) { return false; }
			}
			const FVector WallNormal(-Across.X, -Across.Y, -Across.Z);
			const auto ShoulderNormal = [&](const FVector& P, FVector& OutNormal, FString& OutShoulderError)
			{
				const double Drop = RoofZ - (P.Z - Origin.Z);
				const double Blend = Clamp01((150.0 - Drop) / 115.0);
				return UnitOf(FVector(WallNormal.X * (1.0 - Blend) + ForkDown.X * Blend, WallNormal.Y * (1.0 - Blend) + ForkDown.Y * Blend,
					WallNormal.Z * (1.0 - Blend) + ForkDown.Z * Blend), OutNormal, OutShoulderError);
			};
			const auto ShoulderHost = [&](const FVector& P, uint32& OutCell, FString& OutHostError)
			{
				OutCell = Span;
				return P.Z - Origin.Z < RoofZ - 65 || Fork.RoofAt(P, OutCell, OutHostError);
			};
			// The long lower tongues begin on the pier. Their upper shoulders
			// cross the cornice and shingle into the ceiling mantle.
			static const double Fans[3][8][3] = {
				{{518, 497, 0.064}, {521, 481, 0.225}, {532, 463, 0.392}, {551, 457, 0.551}, {591, 453, 0.712}, {650, 459, 0.835},
					{712, 447, 0.923}, {776, 411, 0.958}},
				{{522, 497, 0.312}, {559, 478, 0.418}, {614, 463, 0.511}, {668, 458, 0.642}, {734, 458, 0.790}, {798, 429, 0.883},
					{857, 378, 0.938}, {908, 321, 0.968}},
				{{630, 497, 0.476}, {680, 474, 0.565}, {745, 462, 0.642}, {819, 460, 0.720}, {889, 445, 0.817}, {951, 407, 0.888},
					{1016, 364, 0.939}, {1072, 305, 0.960}},
			};
			static const double FanWidths[3] = {43.0, 52.0, 48.0};
			static const double FanReliefs[3] = {21.0, 27.0, 23.0};
			for (int32 J = 0; J < 3; ++J)
			{
				TArray<FVector> Blade;
				for (const double (&Station)[3] : Fans[J])
				{
					const FVector2D Turned = Turn(Station[0] + Arm * 9 * Sin(J + Station[2] * 4), Station[1]);
					Blade.Add(Fork.At(Turned.X, Turned.Y, RoofZ * Station[2]));
				}
				if (!AddPlate(Owners, Blade, ShoulderNormal, ShoulderHost, FanWidths[J], FanReliefs[J], 1.25 * J + Arm, {}, OutError)) { return false; }
			}
		}
		else
		{
			TArray<FVector> Controls;
			for (const FVector2D& Station : Plan) { Controls.Add(Fork.At(Station.X, Station.Y, RoofZ - 4.0)); }
			TArray<FVector> Points;
			if (!BridgePath(Controls, Points, OutError)) { return false; }
			for (const FVector& P : Points)
			{
				FHit& Hit = Roof.AddDefaulted_GetRef();
				Hit.Point = P;
				Hit.Normal = ForkDown;
				if (!Fork.RoofAt(P, Hit.Owner, OutError)) { return false; }
			}
		}
		Carriers.Add({Seed, Span, Roof});
		const double Radius = Arm == 0 ? 23.0 : 26.0;
		const double SeedValue = 2.1 + Arm;
		if (!EmitTube(Owners, Fork.World, Roof, TEXT("crown"), Radius, SeedValue, true, false, OutError)) { return false; }
		const TArray<double> Distances = ArcDistances(Roof);
		const double GillAt = Arm == 0 ? 0.46 : 0.55;
		if (!SeatGill(Owners, Fork.World, Radius, SeedValue, GillAt, Arm == 0 ? 1.06 : 1.02, Roof, Distances, OutError)) { return false; }
		const int32 Anchor = ArgMin(Roof.Num(), [&](int32 Index) { return std::fabs(Distances[Index] - GillAt * Distances.Last()); });
		const FVector Centre = Roof[Anchor].Point;
		const uint32 GillCell = Roof[Anchor].Owner;
		const FVector Delta = SubtractPoints(Centre, Origin);
		const double Ca = Dot(Delta, Along);
		const double Cb = Dot(Delta, Across);
		// Follow the fork above each crossing. Successive overlapping shell
		// plates flare sideways over the gill roots and then turn down.
		static const double Fractions[4] = {0.19, 0.32, 0.455, 0.565};
		static const double Spreads[4] = {0, 15, 39, 54};
		for (int32 J = 0; J < 4; ++J)
		{
			const int32 I = ArgMin(Roof.Num(), [&](int32 Index) { return std::fabs(Distances[Index] - Fractions[J] * Distances.Last()); });
			const double A = Dot(SubtractPoints(Roof[I].Point, Origin), Along);
			const double B = Dot(SubtractPoints(Roof[I].Point, Origin), Across);
			const double H = Roof[I].Point.Z - Origin.Z;
			const double Spread = Spreads[J];
			const double Course[5][3] = {{A - 98, B + 37, H + 4}, {A - 37, B + 9, H - 7}, {A + 21, B - 13 - Spread * 0.4, H - 17},
				{A + 91, B - 43 - Spread, H - 21}, {A + 150, B - 58 - Spread, H - 10}};
			TArray<FVector> Blade;
			for (const double (&Station)[3] : Course)
			{
				const FVector2D Turned = Turn(Station[0], Station[1]);
				Blade.Add(Fork.At(Turned.X, Turned.Y, Station[2]));
			}
			const auto Downward = [](const FVector&, FVector& OutNormal, FString&) { OutNormal = ForkDown; return true; };
			if (!AddPlate(Owners, Blade, Downward, RoofAt, 45.0 + 8 * J, 22.0 + 2 * J, 0.77 * J + Arm, {}, OutError)) { return false; }
		}
		FVector Face{ForceInit};
		if (!UnitOf(FVector(-0.70 * Along.X - 0.42 * Across.X + ForkDown.X * 0.63, -0.70 * Along.Y - 0.42 * Across.Y + ForkDown.Y * 0.63,
			-0.70 * Along.Z - 0.42 * Across.Z + ForkDown.Z * 0.63), Face, OutError))
		{
			return false;
		}
		// Last fixed ring of each blade, measured across the six hoods with the
		// full 18 cm lateral wind envelope and 4 cm clearance below the lip.
		static const int32 LipStations[5] = {26, 21, 20, 22, 26};
		static const double Lengths[5] = {85.0, 111.0, 129.0, 119.0, 91.0};
		static const double Widths[5] = {26.0, 31.0, 34.0, 31.0, 24.0};
		for (int32 J = 0; J < 5; ++J)
		{
			const double Shift = (J - 2) * 52.0;
			const double A = Ca + 0.72 * Shift;
			const double B = Cb - 0.69 * Shift;
			const double Length = Lengths[J] * (1.0 - 0.055 * Arm);
			const double Course[5][3] = {{A - 35, B + 31, RoofZ - 18}, {A - 6, B + 7, RoofZ - 30}, {A + 16, B - 16, RoofZ - 47},
				{A + 33, B - 37, RoofZ - Length * 0.75}, {A + 44, B - 62, RoofZ - Length}};
			TArray<FVector> Blade;
			for (const double (&Station)[3] : Course)
			{
				const FVector2D Turned = Turn(Station[0], Station[1]);
				Blade.Add(Fork.At(Turned.X, Turned.Y, Station[2]));
			}
			const auto Facing = [&Face](const FVector&, FVector& OutNormal, FString&) { OutNormal = Face; return true; };
			if (!AddPlate(Owners, Blade, Facing, RoofAt, Widths[J], 18.0, 0.9 * J + Arm, LipStations[J] / 32.0, OutError)) { return false; }
		}
		FOwner* Gill = Owners.Find(GillCell);
		if (!Gill) { OutError = TEXT("gill outside the fork"); return false; }
		const FVector2D Emitter = Turn(Ca, Cb - 25.0);
		Gill->JunctionEmitter = Fork.World.OwnerPoint(*Gill, Fork.At(Emitter.X, Emitter.Y, RoofZ - 60.0));
		const FVector2D Aim = Turn(603.0, -24.0);
		Gill->JunctionAim = Fork.World.OwnerPoint(*Gill, Fork.At(Aim.X, Aim.Y, 23.0));
		// Seat the light on the upright face below the landing, beside the wooden deck.
		if (const uint32* Under = FindPair(Bottoms, Span))
		{
			const double Side = Arm == 0 ? -318.0 : -345.0;
			const FVector Inward(0.8 * Along.X + 0.0, 0.8 * Along.Y + 0.0, 0.8 * Along.Z + 0.6);
			TArray<FHit> Lip;
			for (int32 V = -84; V < 85; V += 7)
			{
				const FVector2D Turned = Turn(506.0 + 4.0 * Cos(V / 44.0), Side + V);
				Lip.Add({Fork.At(Turned.X, Turned.Y, -6.0 + 4.0 * Cos(V / 56.0)), Inward, *Under});
			}
			if (!EmitTube(Owners, Fork.World, Lip, TEXT("ramp_underlip"), 12.5, 1.8 + Arm, true, true, OutError)) { return false; }
			const FVector2D Turned = Turn(512.0, Side);
			if (!Fork.Organ(*Under, Fork.At(Turned.X, Turned.Y, -7.0), Inward, 0.52, 119.0, 305.0, FVector(0.72, 0.40, 0.52), 34.0, OutError))
			{
				return false;
			}
		}
		// A soft return on the far side makes the end of each crossing legible.
		const uint32* End = FindPair(Ends, Span);
		if (!End) { continue; }
		const FRow* Far = RowOf(*End);
		TArray<FPatch> Described;
		if (!Far || !DescribeBridgeRow(*Far, false, Described, OutError)) { return false; }
		TArray<const FPatch*> Faces;
		for (const FPatch& Patch : Described)
		{
			if (Patch.Role == ERole::Wall && Area(Patch.Outline) > 90000.0) { Faces.Add(&Patch); }
		}
		if (*End == Span)
		{
			Faces.RemoveAll([&Along](const FPatch* Patch)
			{
				return !(Dot(FVector(Patch->WorldNormal.X, -Patch->WorldNormal.Y, Patch->WorldNormal.Z), Along) < -0.99);
			});
			if (Faces.IsEmpty()) { OutError = TEXT("The side bay needs a solid end wall for its return light"); return false; }
		}
		if (!Faces.IsEmpty())
		{
			const FPatch* Wall = Faces[0];
			for (const FPatch* Patch : Faces) { if (Area(Patch->Outline) > Area(Wall->Outline)) { Wall = Patch; } }
			double Centres[3] = {};
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				TArray<double> Values;
				for (const FVector& Point : Wall->WorldOutline) { Values.Add(Point[Axis]); }
				Centres[Axis] = Sum(Values) / Wall->WorldOutline.Num();
			}
			const FVector N(Wall->WorldNormal.X, -Wall->WorldNormal.Y, Wall->WorldNormal.Z);
			const FVector Seat = AddPoints(FVector(Centres[0], -Centres[1], Origin.Z + 110.0), ScalePoint(N, 27));
			const bool bSide = *End == Span;
			if (!Fork.Organ(*End, Seat, N, 0.62, bSide ? 155.0 : 102.0, bSide ? 610.0 : 490.0, FVector(0.62, 0.40, 0.56), 41.0, OutError))
			{
				return false;
			}
		}
	}
	if (Bottoms.Num() == 2)
	{
		// The closed back wall and the narrow strip beside the doorway meet
		// opposite the timber bays. Find which arm faces each native surface.
		TArray<FPatch> Described;
		if (!DescribeBridgeRow(*SeedRow, false, Described, OutError)) { return false; }
		TArray<const FPatch*> Walls;
		for (const FPatch& Patch : Described) { if (Patch.Role == ERole::Wall) { Walls.Add(&Patch); } }
		const auto FacesAxis = [](const FPatch& Patch, const FVector& Axis)
		{
			return Dot(FVector(Patch.WorldNormal.X, -Patch.WorldNormal.Y, Patch.WorldNormal.Z), Axis) > 0.99;
		};
		for (int32 I = 0; I < 2; ++I)
		{
			const FVector& Back = Axes[I];
			const FVector& Jamb = Axes[1 - I];
			if (!Walls.ContainsByPredicate([&](const FPatch* Patch) { return FacesAxis(*Patch, Back) && Area(Patch->Outline) > 590000; })) { continue; }
			// The jamb's two solid shoulders flank a portal in this side face.
			bool bOpening = false;
			for (const FPortalRow& Portal : SeedRow->Portals)
			{
				if (!Portal.bHasBounds) { OutError = TEXT("bridge seed opening without bounds"); return false; }
				const FVector& Low = Portal.Min;
				const FVector& High = Portal.Max;
				const FVector Centre = WorldPoint(*SeedRow, FVector((Low.X + High.X) * 50, -((Low.Y + High.Y) * 50), (Low.Z + High.Z) * 50));
				if (std::fabs(Dot(SubtractPoints(Centre, Origin), Jamb) + 500) < 2 && 3.0 < High.Z - Low.Z && High.Z - Low.Z < 5.0)
				{
					bOpening = true;
					break;
				}
			}
			if (!bOpening) { continue; }
			// Offsets run along the unbroken wall and onto the jamb. Both
			// tapered ends recede into the relief, clear of the doorway.
			static const double Profile[9][3] = {{-484, -312, 100}, {-468, -353, 133}, {-462, -407, 173}, {-449, -450, 192}, {-412, -466, 202},
				{-342, -464, 187}, {-258, -465, 161}, {-156, -472, 168}, {-68, -490, 181}};
			TArray<FVector> Points;
			for (const double (&Station)[3] : Profile)
			{
				Points.Add(I == 1 ? Fork.At(Station[0], Station[1], Station[2]) : Fork.At(Station[1], Station[0], Station[2]));
			}
			TArray<FVector> Path;
			if (!BridgePath(Points, Path, OutError)) { return false; }
			TArray<FHit> Hits;
			for (const FVector& P : Path)
			{
				const FVector Delta = SubtractPoints(P, Origin);
				const double Blend = Clamp01(0.5 + (Dot(Delta, Jamb) - Dot(Delta, Back)) / 85.0);
				FHit& Hit = Hits.AddDefaulted_GetRef();
				Hit.Point = P;
				Hit.Owner = Seed;
				if (!UnitOf(FVector((1.0 - Blend) * Jamb.X + Blend * Back.X, (1.0 - Blend) * Jamb.Y + Blend * Back.Y,
					(1.0 - Blend) * Jamb.Z + Blend * Back.Z), Hit.Normal, OutError))
				{
					return false;
				}
			}
			if (!EmitTube(Owners, Fork.World, Hits, TEXT("ramp_return"), 15.0, 3.6, true, true, OutError)) { return false; }
			const FHit& Hit = Hits[ArgMin(Hits.Num(), [&](int32 K) { return Distance3(Hits[K].Point, Points[5]); })];
			if (!Fork.Organ(Seed, AddPoints(Hit.Point, ScalePoint(Hit.Normal, 10)), Hit.Normal, 1.08, 245.0, 740.0, FVector(0.69, 0.46, 0.73), 62.0,
				OutError))
			{
				return false;
			}
			if (!ExtendWallToCanopy(Fork, Seed, I, Crowns, OutError)) { return false; }
			break;
		}
	}
	OutFitted = FOwners();
	for (TUniquePtr<FOwner>& Owner : Owners.Items)
	{
		if (!Owner->Groups.IsEmpty() || !Owner->Spines.IsEmpty() || !Owner->SpineLights.IsEmpty() || Owner->GillMount)
		{
			OutFitted.Items.Add(MoveTemp(Owner));
		}
	}
	return true;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
