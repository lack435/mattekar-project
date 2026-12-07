#include "AcOlthoiWideRoomGeneratorRoom.h"

#include "AcBridgeLog.h"
#include "AcOlthoiWideRoomGeneratorFloors.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorRamp.h"
#include "AcOlthoiWideRoomGeneratorSpine.h"

#include "HAL/PlatformTime.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Hypot;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::RoundTo;

bool IsWideRoomCandidate(const FAcEnvCell& Cell)
{
	if (Cell.Patches.Num() <= 1) { return false; }
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Cell.Surfaces[Patch.Slot] != GroundFinish || !(Patch.Normal.Z > .999)) { return false; }
	}
	return true;
}

// The profile's numbers are round()ed decimals read back from JSON; equal decimals are equal doubles.
static bool Same(double A, double B)
{
	return A == B || std::fabs(A - B) <= 1e-12 * FMath::Max(std::fabs(A), std::fabs(B));
}

static bool SameVector(const FVector& A, const FVector& B)
{
	return Same(A.X, B.X) && Same(A.Y, B.Y) && Same(A.Z, B.Z);
}

static FVector JsonVector(const TSharedPtr<FJsonValue>& Value)
{
	const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
	return FVector(Items[0]->AsNumber(), Items[1]->AsNumber(), Items[2]->AsNumber());
}

bool FWideRoomLayouts::Load(const FAcOlthoiWideRoomRecipe& Recipe)
{
	Variants.Reset();
	TSharedPtr<FJsonObject> Profile;
	if (!ReadJson(Recipe, TEXT("json/profile/olthoi_wide_room_profile"), Profile)) { return false; }
	const auto ReadRow = [](const FJsonObject& Object)
	{
		FRowShape Row;
		Row.bRoom = Object.GetBoolField(TEXT("room"));
		Row.Position = JsonVector(Object.TryGetField(TEXT("position")));
		Row.Facing = JsonVector(Object.TryGetField(TEXT("facing")));
		const TArray<TSharedPtr<FJsonValue>>& Bounds = Object.GetArrayField(TEXT("bounds"));
		Row.Low = JsonVector(Bounds[0]);
		Row.High = JsonVector(Bounds[1]);
		for (const TSharedPtr<FJsonValue>& Value : Object.GetArrayField(TEXT("faces")))
		{
			const TArray<TSharedPtr<FJsonValue>>& Face = Value->AsArray();
			Row.Faces.Add({static_cast<uint32>(Face[0]->AsNumber()), JsonVector(Face[1]), Face[2]->AsNumber(), Face[3]->AsNumber()});
		}
		for (const TSharedPtr<FJsonValue>& Value : Object.GetArrayField(TEXT("portals")))
		{
			const TArray<TSharedPtr<FJsonValue>>& Portal = Value->AsArray();
			FPortal& Entry = Row.Portals.AddDefaulted_GetRef();
			Entry.Position = JsonVector(Portal[0]);
			if (Portal[1]->Type == EJson::Array)
			{
				Entry.bBounds = true;
				Entry.Low = JsonVector(Portal[1]->AsArray()[0]);
				Entry.High = JsonVector(Portal[1]->AsArray()[1]);
			}
		}
		return Row;
	};
	TArray<FRowShape> Shared;
	for (const TSharedPtr<FJsonValue>& Value : Profile->GetArrayField(TEXT("shared"))) { Shared.Add(ReadRow(*Value->AsObject())); }
	const TSharedPtr<FJsonObject> Sections = Profile->GetObjectField(TEXT("sections"));
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Variant : Profile->GetObjectField(TEXT("variants"))->Values)
	{
		TArray<FRowShape> Rows = Shared;
		for (const TSharedPtr<FJsonValue>& Name : Variant.Value->AsArray())
		{
			for (const TSharedPtr<FJsonValue>& Value : Sections->GetArrayField(Name->AsString())) { Rows.Add(ReadRow(*Value->AsObject())); }
		}
		Variants.Emplace(Variant.Key, MoveTemp(Rows));
	}
	return !Variants.IsEmpty();
}

// rounded(): round(v, digits) or 0., so -0.0 reads as 0.0.
static FVector Rounded(const FVector& Value, int32 Digits = 3)
{
	return FVector(RoundTo(Value.X, Digits) + 0.0, RoundTo(Value.Y, Digits) + 0.0, RoundTo(Value.Z, Digits) + 0.0);
}

// The multiset comparisons stand in for profile.ordered and sorted(..., key=str): equal rows in any order.
template <typename ItemType, typename EqualType>
static bool SameMultiset(TConstArrayView<ItemType> Left, TConstArrayView<ItemType> Right, EqualType Equal)
{
	if (Left.Num() != Right.Num()) { return false; }
	TArray<bool> Used;
	Used.Init(false, Right.Num());
	for (const ItemType& Item : Left)
	{
		bool bFound = false;
		for (int32 Index = 0; Index < Right.Num() && !bFound; ++Index)
		{
			if (!Used[Index] && Equal(Item, Right[Index])) { Used[Index] = bFound = true; }
		}
		if (!bFound) { return false; }
	}
	return true;
}

bool FWideRoomLayouts::Match(TConstArrayView<FRow> Rows, const FFrame& Frame, FString& OutName) const
{
	OutName.Reset();
	TArray<FRowShape> Described;
	for (const FRow& Row : Rows)
	{
		FVector Direction{ForceInit};
		Rotate(FVector(1.0, 0.0, 0.0), SpineRotation(Row.Rotation), Direction);
		FRowShape& Shape = Described.AddDefaulted_GetRef();
		Shape.bRoom = Row.bRoom;
		Shape.Position = Rounded(Frame.Local(WorldPoint(Row, FVector(0.0, 0.0, 0.0))));
		Shape.Facing = Rounded(FVector(Dot(Direction, Frame.X), Dot(Direction, Frame.Y), Direction.Z), 5);
		Shape.Low = Rounded(Row.Low);
		Shape.High = Rounded(Row.High);
		for (const FFace& Face : Row.Faces)
		{
			Shape.Faces.Add({Face.Finish, Rounded(Face.Normal, 5), RoundTo(Face.Distance, 3), RoundTo(Face.Area, 3)});
		}
		for (const FPortalRow& Portal : Row.Portals)
		{
			const FRow* Other = Rows.FindByPredicate([&Portal](const FRow& Candidate) { return Candidate.Cell == Portal.Other; });
			if (!Other) { continue; }
			FPortal& Entry = Shape.Portals.AddDefaulted_GetRef();
			Entry.Position = Rounded(Frame.Local(WorldPoint(*Other, FVector(0.0, 0.0, 0.0))));
			Entry.bBounds = Portal.bHasBounds;
			if (Portal.bHasBounds)
			{
				Entry.Low = Rounded(Portal.Min);
				Entry.High = Rounded(Portal.Max);
			}
		}
	}
	const auto SameFace = [](const FFace& A, const FFace& B)
	{
		return A.Finish == B.Finish && SameVector(A.Normal, B.Normal) && Same(A.Distance, B.Distance) && Same(A.Area, B.Area);
	};
	const auto SamePortal = [](const FPortal& A, const FPortal& B)
	{
		return SameVector(A.Position, B.Position) && A.bBounds == B.bBounds && (!A.bBounds || (SameVector(A.Low, B.Low) && SameVector(A.High, B.High)));
	};
	const auto SameRow = [&](const FRowShape& A, const FRowShape& B)
	{
		return A.bRoom == B.bRoom && SameVector(A.Position, B.Position) && SameVector(A.Facing, B.Facing) && SameVector(A.Low, B.Low) &&
			SameVector(A.High, B.High) && SameMultiset<FFace>(A.Faces, B.Faces, SameFace) && SameMultiset<FPortal>(A.Portals, B.Portals, SamePortal);
	};
	for (const TPair<FString, TArray<FRowShape>>& Variant : Variants)
	{
		if (SameMultiset<FRowShape>(Described, Variant.Value, SameRow))
		{
			OutName = Variant.Key;
			return true;
		}
	}
	return false;
}

// audition_olthoi_room.CORNER_PLANES / CORNER_ROOF_PLANES: the reusable corner kit's analytic planes.
struct FPlane
{
	uint32 Finish;
	double Normal[3];
	double Distance;
	double Area;
};
static const FPlane CornerPlanes[] = {
	{WallFinish, {0, -1, 0}, -5, 7.5},
	{WallFinish, {.2248595, -.899438, -.3747658}, -5.6214876, 13.341664},
	{WallFinish, {.5547002, -.8320503, 0}, -4.1602516, 5.408327},
	{WallFinish, {.899438, -.2248595, -.3747658}, -5.6214876, 13.341664},
	{WallFinish, {.8320503, -.5547002, 0}, -4.1602511, 5.408327},
	{WallFinish, {1, 0, 0}, -5, 7.5},
	{GroundFinish, {.3244428, -.4866643, .8111071}, 0, 9.246621},
	{GroundFinish, {.4866643, -.3244428, .8111071}, 0, 9.246621},
	{GroundFinish, {0, -.5144957, .8574929}, 0, 29.154758},
	{GroundFinish, {0, 0, 1}, 0, 25},
	{GroundFinish, {.5144957, 0, .8574929}, 0, 29.154758}};
static const FPlane CornerRoofPlanes[] = {
	{RoofFinish, {.5144957, 0, -.8574929}, -2.5724788, 14.57738},
	{RoofFinish, {.6172134, -.1543033, -.7715167}, -2.3145502, 19.442223},
	{RoofFinish, {0, -.5144957, -.8574929}, -2.5724788, 14.57738},
	{RoofFinish, {.1543033, -.6172134, -.7715167}, -2.3145502, 19.442223},
	{RoofFinish, {0, 0, -1}, -3, 25}};

/** reusable_group, reduced to what generate keeps of it: none, a floor corner or a roof corner. */
enum class ECorner : uint8 { None, Floor, Roof };

static ECorner ReusableGroup(const FRow& Row)
{
	const auto Matches = [&Row](TConstArrayView<FPlane> Planes, double Height)
	{
		if (Row.Faces.Num() != Planes.Num()) { return false; }
		const double Expected[2][3] = {{-5, -5, 0}, {5, 5, Height}};
		const FVector* Actual[2] = {&Row.Low, &Row.High};
		for (int32 Corner = 0; Corner < 2; ++Corner)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (std::fabs((*Actual[Corner])[Axis] - Expected[Corner][Axis]) > .002) { return false; }
			}
		}
		for (const FPlane& Plane : Planes)
		{
			const bool bFound = Row.Faces.ContainsByPredicate([&Plane](const FFace& Face)
			{
				const double Apart = Max(Max(std::fabs(Face.Normal.X - Plane.Normal[0]), std::fabs(Face.Normal.Y - Plane.Normal[1])),
					std::fabs(Face.Normal.Z - Plane.Normal[2]));
				return Face.Finish == Plane.Finish && Apart < .0001 && std::fabs(Face.Distance - Plane.Distance) < .001 &&
					std::fabs(Face.Area - Plane.Area) < .005;
			});
			if (!bFound) { return false; }
		}
		return true;
	};
	if (Matches(CornerPlanes, 6)) { return ECorner::Floor; }
	if (Matches(CornerRoofPlanes, 3)) { return ECorner::Roof; }
	return ECorner::None;
}

static const ERole Roles[3] = {ERole::Floor, ERole::Wall, ERole::Crown};
static const TCHAR* RoleNames[3] = {TEXT("floor"), TEXT("wall"), TEXT("crown")};

bool FitSurfaceOwners(TConstArrayView<FRow> Rows, TConstArrayView<const FRow*> Selected, TConstArrayView<uint32> Ramps,
	const FFitInputs& Inputs, FOwners& OutOwners, FString& OutError)
{
	// Include neighbouring room patches in the edge test even when another kit
	// already owns them. Only the requested cells receive new meshes.
	TArray<FRow> Described;
	for (const FRow& Row : Rows) { if (Row.bRoom || Ramps.Contains(Row.Cell)) { Described.Add(Row); } }
	TArray<FPatch> Patches;
	if (!Describe(Described, Ramps, Patches, OutError)) { return false; }
	TArray<const FPatch*> Pointers;
	for (const FPatch& Patch : Patches) { Pointers.Add(&Patch); }
	TArray<TArray<bool>> Boundaries;
	for (const FPatch& Patch : Patches) { Boundaries.Add(ExposedEdges(Patch, Pointers)); }
	const auto Sample = [&Inputs](ERole Role, double U, double V) { return Inputs.Relief(Role, U, V); };
	for (const FRow* Row : Selected)
	{
		FOwner& Owner = OutOwners.Assign(Row->Cell);
		ResetOwner(Owner, *Row);
		for (int32 Role = 0; Role < 3; ++Role)
		{
			TArray<int32> Chosen;
			for (int32 Index = 0; Index < Patches.Num(); ++Index)
			{
				if (Patches[Index].Cell == Row->Cell && Patches[Index].Role == Roles[Role]) { Chosen.Add(Index); }
			}
			if (Chosen.IsEmpty()) { continue; }
			FLevels Levels;
			for (const double Step : {12.5, 25., 50., 100.})
			{
				TArray<FMesh> Parts;
				for (const int32 Index : Chosen) { Parts.Add(Build(Patches[Index], Step, Sample, Boundaries[Index])); }
				Levels.Add(Combine(Parts));
			}
			Owner.Groups.Set(RoleNames[Role], MoveTemp(Levels));
		}
		Owner.bCentralRoof = Row->Faces.Num() == 1 && Row->Faces[0].Finish == RoofFinish;
	}
	return true;
}

// audition_olthoi_room.generate's fit_surfaces over the room and its ramp, then the corner donors in the entrance frame.
static bool FitSurfaces(TConstArrayView<FRow> Rows, uint32 RampCell, const FFrame& Frame, const FFitInputs& Inputs, FOwners& OutOwners,
	FString& OutError)
{
	TArray<const FRow*> Selected;
	for (const FRow& Row : Rows) { if (Row.bRoom || Row.Cell == RampCell) { Selected.Add(&Row); } }
	const uint32 Ramps[1] = {RampCell};
	if (!FitSurfaceOwners(Rows, Selected, Ramps, Inputs, OutOwners, OutError)) { return false; }
	for (const FRow* Row : Selected)
	{
		FOwner& Owner = *OutOwners.Find(Row->Cell);
		const ECorner Corner = ReusableGroup(*Row);
		if (Corner != ECorner::None)
		{
			// Assign the wall and light donors in the entrance frame, so rotating a
			// complete gallery keeps the same entrance and rear wall material joins.
			const FVector Local = Frame.LocalOf(Owner, FVector(0.0, 0.0, 0.0));
			const TCHAR* Letter = Local.X > 0 ? (Local.Y > 0 ? TEXT("C") : TEXT("B")) : (Local.Y > 0 ? TEXT("D") : TEXT("A"));
			Owner.ReuseGroup = FString(TEXT("Corner")) + Letter + (Corner == ECorner::Roof ? TEXT("Roof") : TEXT(""));
		}
	}
	return true;
}

// olthoi_floor_growth.lip_clearance: push the inward tips clear of the opposite ramp opening.
namespace
{
	struct FClearance
	{
		TArray<FVector2D> Planes;
		double Anchor = 0.0;

		FVector2D Seat(double X, double Y) const
		{
			const double Pair[2] = {X, Y};
			const double Radius = Hypot(Pair);
			if (Radius >= Anchor || Radius == 0) { return FVector2D(X, Y); }
			double Lowest = INFINITY;
			double Highest = -INFINITY;
			bool bFirst = true;
			for (const FVector2D& Plane : Planes)
			{
				const double Value = (Plane.X * X + Plane.Y * Y) / Radius;
				Lowest = bFirst ? Value : Min(Lowest, Value);
				Highest = bFirst ? Value : Max(Highest, Value);
				bFirst = false;
			}
			const double OldEdge = -1 / Lowest;
			const double NewEdge = 1 / Highest;
			const double T = Min(1., Max(0., (Anchor - Radius) / (Anchor - OldEdge)));
			const double Factor = 1 + Max(0., NewEdge - OldEdge) * T * T * (3 - 2 * T) / Radius;
			return FVector2D(X * Factor, Y * Factor);
		}
	};
}

static FClearance LipClearance(TConstArrayView<FVector> Outline)
{
	FClearance Result;
	for (int32 Index = 0; Index < Outline.Num(); ++Index)
	{
		const FVector& A = Outline[Index];
		const FVector& B = Outline[(Index + 1) % Outline.Num()];
		const double NX = B.Y - A.Y;
		const double NY = A.X - B.X;
		const double Offset = NX * A.X + NY * A.Y;
		Result.Planes.Emplace(NX / Offset, NY / Offset);
	}
	double Largest = 0.0;
	for (int32 Index = 0; Index < Outline.Num(); ++Index)
	{
		const double Pair[2] = {Outline[Index].X, Outline[Index].Y};
		Largest = Index ? Max(Largest, Hypot(Pair)) : Hypot(Pair);
	}
	Result.Anchor = 1.5 * Largest;
	return Result;
}

static bool FitToFloor(FOwners& Owners, const FFrame& Frame, const TOptional<FClearance>& Clearance, const FSurfaces* Fallback,
	const FFitInputs& Inputs, FString& OutError);

static bool FitFloorGrowth(FOwners& Owners, TConstArrayView<FRow> Rows, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError)
{
	TOptional<FClearance> Clearance;
	FRampContext Context;
	if (!RampContext(Rows, Context, OutError)) { return false; }
	if (Context.Ramp)
	{
		FVector A{ForceInit}, Tip{ForceInit}, B{ForceInit}, Forward{ForceInit};
		if (!Ledge(*Context.Ramp, *Context.Outlet, Frame, A, Tip, B, Forward, OutError)) { return false; }
		if (Forward.X < 0)
		{
			FVector End{ForceInit};
			if (!TailEnd(*Context.Ramp, B, Tip, Frame, End, OutError)) { return false; }
			const FVector Outline[4] = {A, Tip, B, End};
			Clearance = LipClearance(Outline);
		}
	}
	return FitToFloor(Owners, Frame, Clearance, nullptr, Inputs, OutError);
}

bool FitGrowthToFloor(FOwners& Owners, const FFrame& Frame, const FSurfaces* Fallback, const FFitInputs& Inputs, FString& OutError)
{
	return FitToFloor(Owners, Frame, TOptional<FClearance>(), Fallback, Inputs, OutError);
}

static bool FitToFloor(FOwners& Owners, const FFrame& Frame, const TOptional<FClearance>& Clearance, const FSurfaces* Fallback,
	const FFitInputs& Inputs, FString& OutError)
{
	FSurfaces Floor(Fallback);
	for (const TUniquePtr<FOwner>& Item : Owners.Items)
	{
		const FOwner& Record = *Item;
		if (const FLevels* Levels = Record.Groups.Find(TEXT("floor")))
		{
			Floor.Append(Record.Cell, EKind::Floor, (*Levels)[0], [&](const FVector& Point) { return Frame.LocalOf(Record, Point); });
		}
	}
	TSharedPtr<FJsonObject> Template;
	if (!ReadJson(*Inputs.Recipe, TEXT("json/floor_growth"), Template)) { OutError = TEXT("floor growth template missing"); return false; }
	const double HalfCm = Template->GetNumberField(TEXT("half_cm"));
	const double Scale[2] = {Frame.Half[0] / HalfCm, Frame.Half[1] / HalfCm};
	for (const TCHAR* Finish : {TEXT("chitin"), TEXT("film"), TEXT("light")})
	{
		const TSharedPtr<const TArray<FAcOlthoiWideRoomRecipe::FLevel>> Levels = Inputs.Recipe->FindLevels(FString(TEXT("mesh/floor_growth/")) + Finish);
		if (!Levels || Levels->IsEmpty()) { OutError = TEXT("floor growth level missing"); return false; }
		TArray<TArray<TPair<uint32, FMesh>>> Fitted;
		for (const FAcOlthoiWideRoomRecipe::FLevel& Level : *Levels)
		{
			const FAcOlthoiWideRoomRecipe::FChannel* Points = Level.Find(TEXT("points"));
			const FAcOlthoiWideRoomRecipe::FChannel* Indices = Level.Find(TEXT("indices"));
			if (!Points || !Indices || Points->Stride != 9) { OutError = TEXT("floor growth level malformed"); return false; }
			const int32 Count = Points->Values.Num() / 9;
			TArray<FVector> Positions;
			TArray<uint32> Hosts;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const double* Field = Points->Values.GetData() + Index * 9;
				double X = Field[0] * Scale[0];
				double Y = Field[1] * Scale[1];
				if (Clearance)
				{
					const FVector2D Seated = Clearance->Seat(X, Y);
					X = Seated.X;
					Y = Seated.Y;
				}
				const TOptional<FHit> Hit = Floor.Sample(EKind::Floor, X, Y);
				if (!Hit) { OutError = TEXT("Olthoi growth has no floor"); return false; }
				Positions.Emplace(X, Y, Hit->Point.Z + Field[2]);
				Hosts.Add(Hit->Owner);
			}
			TArray<TPair<uint32, FMesh>>& Parts = Fitted.AddDefaulted_GetRef();
			TArray<TMap<int32, int32>> Remaps;
			for (int32 Offset = 0; Offset + 2 < Indices->Indices.Num(); Offset += 3)
			{
				const int32 Face[3] = {static_cast<int32>(Indices->Indices[Offset]), static_cast<int32>(Indices->Indices[Offset + 1]),
					static_cast<int32>(Indices->Indices[Offset + 2])};
				uint32 Host = Hosts[Face[0]];
				if (Hosts[Face[1]] != Host || Hosts[Face[2]] != Host)
				{
					double Middle[2] = {};
					for (int32 Axis = 0; Axis < 2; ++Axis)
					{
						const double Values[3] = {Positions[Face[0]][Axis], Positions[Face[1]][Axis], Positions[Face[2]][Axis]};
						Middle[Axis] = Sum(Values) / 3;
					}
					const TOptional<FHit> Hit = Floor.Sample(EKind::Floor, Middle[0], Middle[1]);
					if (!Hit) { OutError = TEXT("Olthoi growth crosses an unsupported floor opening"); return false; }
					Host = Hit->Owner;
				}
				int32 Part = Parts.IndexOfByPredicate([Host](const TPair<uint32, FMesh>& Item) { return Item.Key == Host; });
				if (Part == INDEX_NONE)
				{
					Part = Parts.Emplace(Host, FMesh());
					Remaps.AddDefaulted();
				}
				FMesh& Mesh = Parts[Part].Value;
				const FOwner* Owner = Owners.Find(Host);
				if (!Owner) { OutError = TEXT("growth owner missing"); return false; }
				for (const int32 Corner : Face)
				{
					int32* Known = Remaps[Part].Find(Corner);
					if (!Known)
					{
						Known = &Remaps[Part].Add(Corner, Mesh.Vertices.Num());
						Mesh.Vertices.Add(Frame.OwnerPoint(*Owner, Positions[Corner]));
						const double* Field = Points->Values.GetData() + Corner * 9;
						Mesh.Uvs.Emplace(Field[3], Field[4]);
						Mesh.Colors.Emplace(Field[5], Field[6], Field[7], Field[8]);
					}
					Mesh.Triangles.Add(*Known);
				}
			}
		}
		for (const TPair<uint32, FMesh>& Part : Fitted[0])
		{
			// An isolated sliver on a cell boundary can collapse out of the coarsest level.
			FLevels Meshes{Part.Value};
			for (int32 Level = 1; Level < Fitted.Num(); ++Level)
			{
				const TPair<uint32, FMesh>* Lower = Fitted[Level].FindByPredicate([&Part](const TPair<uint32, FMesh>& Item) { return Item.Key == Part.Key; });
				Meshes.Add(Lower ? Lower->Value : Meshes.Last());
			}
			Owners.Find(Part.Key)->Growth.Set(FString(TEXT("growth_")) + Finish, MoveTemp(Meshes));
		}
	}
	return true;
}

// olthoi_room_kit.fit_wall_spans: the authored back and entrance skins replace the fitted wall.
static bool FitWallSpans(FOwners& Owners, TConstArrayView<FRow> Rows, const FFitInputs& Inputs, FString& OutError)
{
	for (const FRow& Row : Rows)
	{
		FOwner* Owner = Owners.Find(Row.Cell);
		if (!Owner || !Owner->Groups.Contains(TEXT("wall")) || !Owner->ReuseGroup.IsEmpty()) { continue; }
		TSet<FString> Corners;
		for (const FPortalRow& Portal : Row.Portals)
		{
			const FOwner* Other = Owners.Find(Portal.Other);
			Corners.Add(Other ? Other->ReuseGroup : FString());
		}
		FString Name;
		if (Owner->Spines.Contains(TEXT("jambs")) && Corners.Contains(TEXT("CornerD"))) { Name = TEXT("entrance"); }
		else if (Corners.Contains(TEXT("CornerB")) && Corners.Contains(TEXT("CornerC"))) { Name = TEXT("back"); }
		else { continue; }
		TArray<FMesh> Levels;
		if (!RecipeLevels(*Inputs.Recipe, TEXT("mesh/wall_") + Name, Levels) || Levels.Num() != 4)
		{
			OutError = TEXT("authored wall skin missing from the recipe");
			return false;
		}
		Owner->Groups.Set(TEXT("wall"), MoveTemp(Levels));
		Owner->WallSkin = Name;
	}
	return true;
}

bool FitWideRoom(TConstArrayView<FRow> Rows, const FFrame& Frame, const FFitInputs& Inputs, bool bBankFillet, FOwners& OutOwners,
	FString& OutError)
{
	FRampContext Context;
	if (!RampContext(Rows, Context, OutError)) { return false; }
	if (!Context.Ramp) { OutError = TEXT("no ramp context"); return false; }
	OutOwners.Items.Reset();
	double Seconds[6] = {};
	double Clock = FPlatformTime::Seconds();
	const auto Lap = [&Clock](double& OutSeconds)
	{
		const double Now = FPlatformTime::Seconds();
		OutSeconds = Now - Clock;
		Clock = Now;
		return true;
	};
	const bool bFitted = FitSurfaces(Rows, Context.Ramp->Cell, Frame, Inputs, OutOwners, OutError) && Lap(Seconds[0]) &&
		FitSpines(OutOwners, Rows, Frame, Inputs, OutError) && Lap(Seconds[1]) && FitEntrances(OutOwners, Rows, Inputs, OutError) &&
		Lap(Seconds[2]) && FitRamp(OutOwners, Rows, Frame, Inputs, OutError) && Lap(Seconds[3]) &&
		FitFloorGrowth(OutOwners, Rows, Frame, Inputs, OutError) && Lap(Seconds[4]) && FitWallSpans(OutOwners, Rows, Inputs, OutError) &&
		(!bBankFillet || FitBankFillet(OutOwners, Frame, Inputs, OutError)) && Lap(Seconds[5]);
	UE_LOG(LogAcWorldStream, Verbose, TEXT("OlthoiWideRoom: fit phases surfaces %.3f spines %.3f entrances %.3f ramp %.3f growth %.3f walls %.3f s"),
		Seconds[0], Seconds[1], Seconds[2], Seconds[3], Seconds[4], Seconds[5]);
	return bFitted;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
