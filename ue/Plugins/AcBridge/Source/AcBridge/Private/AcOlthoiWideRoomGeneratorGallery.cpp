#include "AcOlthoiWideRoomGeneratorGallery.h"

#include "AcOlthoiWideRoomGeneratorFloors.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorRoom.h"
#include "AcOlthoiWideRoomGeneratorSpine.h"
#include "Algo/StableSort.h"
#include "Dom/JsonValue.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Cross;
using AcOlthoiGeneratorMath::Distance3;
using AcOlthoiGeneratorMath::Repr;
using AcOlthoiGeneratorMath::RoundTo;

static constexpr uint32 TunnelWallFinish = 0x08000110;
static constexpr uint32 TunnelRoofFinish = 0x08000111;

static bool HasBank(const FAcEnvCell& Cell, double X, double Y, double Z)
{
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Cell.Surfaces.IsValidIndex(Patch.Slot) && Cell.Surfaces[Patch.Slot] == GroundFinish && std::fabs(Patch.Normal.X - X) < .0001 &&
			std::fabs(Patch.Normal.Y - Y) < .0001 && std::fabs(Patch.Normal.Z - Z) < .0001)
		{
			return true;
		}
	}
	return false;
}

bool IsClosedBankCandidate(const FAcEnvCell& Cell)
{
	// The irregular bank on the closed end is a cheap seed. Admission compares
	// every section and its openings, including the adjoining tunnel.
	return Cell.Surfaces.Contains(WallFinish) && HasBank(Cell, -.172312, -.506800, .844667);
}

bool IsOffsetBankCandidate(const FAcEnvCell& Cell)
{
	return Cell.Patches.Num() == 12 && Cell.Surfaces.Contains(WallFinish) && HasBank(Cell, -.457496, .457496, .762493);
}

// profile.rounded: round(v, digits) or 0.
static FVector GalleryRounded(const FVector& Value, int32 Digits = 3)
{
	return FVector(RoundTo(Value.X, Digits) + 0.0, RoundTo(Value.Y, Digits) + 0.0, RoundTo(Value.Z, Digits) + 0.0);
}

static FString ReprList(const FVector& Value)
{
	return TEXT("[") + Repr(Value.X) + TEXT(", ") + Repr(Value.Y) + TEXT(", ") + Repr(Value.Z) + TEXT("]");
}

// Python list ordering: the first unequal item decides.
static int32 CompareVectors(const FVector& A, const FVector& B)
{
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (A[Axis] < B[Axis]) { return -1; }
		if (A[Axis] > B[Axis]) { return 1; }
	}
	return 0;
}

// The decimals compared here were round()ed on both sides; JSON parsing may differ by an ulp.
static bool GallerySame(double A, double B)
{
	return A == B || std::fabs(A - B) <= 1e-12 * FMath::Max(std::fabs(A), std::fabs(B));
}

static bool GallerySameVector(const FVector& A, const FVector& B)
{
	return GallerySame(A.X, B.X) && GallerySame(A.Y, B.Y) && GallerySame(A.Z, B.Z);
}

static FVector GalleryVector(const TSharedPtr<FJsonValue>& Value)
{
	const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
	return FVector(Items[0]->AsNumber(), Items[1]->AsNumber(), Items[2]->AsNumber());
}

namespace
{
	struct FDescribedPortal
	{
		FVector Position{ForceInit};
		bool bBounds = false;
		FVector Low{ForceInit};
		FVector High{ForceInit};
		FString Text;
	};

	/** One profile.describe row. */
	struct FDescribedRow
	{
		bool bRoom = false;
		FVector Position{ForceInit};
		FVector Facing{ForceInit};
		FVector Low{ForceInit};
		FVector High{ForceInit};
		TArray<FFace> Faces;
		FString FacesText;
		TArray<FDescribedPortal> Portals;
	};
}

// profile.describe(rows, frame): rounded rows in profile.ordered order, faces sorted, portals by str().
static bool DescribeRows(TConstArrayView<FRow> Rows, const FFrame& Frame, TArray<FDescribedRow>& OutRows)
{
	OutRows.Reset();
	for (const FRow& Row : Rows)
	{
		FVector Direction{ForceInit};
		if (!Rotate(FVector(1.0, 0.0, 0.0), SpineRotation(Row.Rotation), Direction)) { return false; }
		FDescribedRow& Shape = OutRows.AddDefaulted_GetRef();
		Shape.bRoom = Row.bRoom;
		Shape.Position = GalleryRounded(Frame.Local(WorldPoint(Row, FVector(0.0, 0.0, 0.0))));
		Shape.Facing = GalleryRounded(FVector(Dot(Direction, Frame.X), Dot(Direction, Frame.Y), Direction.Z), 5);
		Shape.Low = GalleryRounded(Row.Low);
		Shape.High = GalleryRounded(Row.High);
		for (const FFace& Face : Row.Faces)
		{
			Shape.Faces.Add({Face.Finish, GalleryRounded(Face.Normal, 5), RoundTo(Face.Distance, 3), RoundTo(Face.Area, 3)});
		}
		Algo::StableSort(Shape.Faces, [](const FFace& A, const FFace& B)
		{
			if (A.Finish != B.Finish) { return A.Finish < B.Finish; }
			if (const int32 Order = CompareVectors(A.Normal, B.Normal)) { return Order < 0; }
			if (A.Distance != B.Distance) { return A.Distance < B.Distance; }
			return A.Area < B.Area;
		});
		TArray<FString> Items;
		for (const FFace& Face : Shape.Faces)
		{
			Items.Add(FString::Printf(TEXT("[%u, "), Face.Finish) + ReprList(Face.Normal) + TEXT(", ") + Repr(Face.Distance) + TEXT(", ") +
				Repr(Face.Area) + TEXT("]"));
		}
		Shape.FacesText = TEXT("[") + FString::Join(Items, TEXT(", ")) + TEXT("]");
		for (const FPortalRow& Portal : Row.Portals)
		{
			const FRow* Other = Rows.FindByPredicate([&Portal](const FRow& Candidate) { return Candidate.Cell == Portal.Other; });
			if (!Other) { continue; }
			FDescribedPortal& Entry = Shape.Portals.AddDefaulted_GetRef();
			Entry.Position = GalleryRounded(Frame.Local(WorldPoint(*Other, FVector(0.0, 0.0, 0.0))));
			Entry.bBounds = Portal.bHasBounds;
			if (Portal.bHasBounds)
			{
				Entry.Low = GalleryRounded(Portal.Min);
				Entry.High = GalleryRounded(Portal.Max);
			}
			Entry.Text = TEXT("[") + ReprList(Entry.Position) + TEXT(", ") +
				(Entry.bBounds ? TEXT("[") + ReprList(Entry.Low) + TEXT(", ") + ReprList(Entry.High) + TEXT("]") : FString(TEXT("None"))) + TEXT("]");
		}
		Algo::StableSort(Shape.Portals, [](const FDescribedPortal& A, const FDescribedPortal& B)
		{
			return A.Text.Compare(B.Text, ESearchCase::CaseSensitive) < 0;
		});
	}
	Algo::StableSort(OutRows, [](const FDescribedRow& A, const FDescribedRow& B)
	{
		if (const int32 Order = CompareVectors(A.Position, B.Position)) { return Order < 0; }
		if (A.bRoom != B.bRoom) { return !A.bRoom; }
		return A.FacesText.Compare(B.FacesText, ESearchCase::CaseSensitive) < 0;
	});
	return true;
}

static bool SameFaces(TConstArrayView<FFace> A, TConstArrayView<FFace> B)
{
	if (A.Num() != B.Num()) { return false; }
	for (int32 Index = 0; Index < A.Num(); ++Index)
	{
		if (A[Index].Finish != B[Index].Finish || !GallerySameVector(A[Index].Normal, B[Index].Normal) || !GallerySame(A[Index].Distance, B[Index].Distance) ||
			!GallerySame(A[Index].Area, B[Index].Area))
		{
			return false;
		}
	}
	return true;
}

// gallery.layout(rows, frame) == Layout: each analytic section once in first-appearance order, then the cells.
static bool MatchesLayout(TConstArrayView<FRow> Rows, const FFrame& Frame, const FJsonObject& Layout)
{
	TArray<FDescribedRow> Described;
	if (!DescribeRows(Rows, Frame, Described)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>& Sections = Layout.GetArrayField(TEXT("sections"));
	const TArray<TSharedPtr<FJsonValue>>& Cells = Layout.GetArrayField(TEXT("cells"));
	if (Cells.Num() != Described.Num()) { return false; }
	TArray<const FDescribedRow*> Unique;
	for (int32 Index = 0; Index < Described.Num(); ++Index)
	{
		const FDescribedRow& Row = Described[Index];
		int32 Section = Unique.IndexOfByPredicate([&Row](const FDescribedRow* Other)
		{
			return Other->Low == Row.Low && Other->High == Row.High && Other->Faces.Num() == Row.Faces.Num() &&
				[&]() {
					for (int32 Face = 0; Face < Row.Faces.Num(); ++Face)
					{
						const FFace& A = Row.Faces[Face];
						const FFace& B = Other->Faces[Face];
						if (A.Finish != B.Finish || A.Normal != B.Normal || A.Distance != B.Distance || A.Area != B.Area) { return false; }
					}
					return true;
				}();
		});
		if (Section == INDEX_NONE) { Section = Unique.Add(&Row); }
		const FJsonObject& Cell = *Cells[Index]->AsObject();
		if (static_cast<int32>(Cell.GetNumberField(TEXT("section"))) != Section || Cell.GetBoolField(TEXT("room")) != Row.bRoom ||
			!GallerySameVector(GalleryVector(Cell.TryGetField(TEXT("position"))), Row.Position) ||
			!GallerySameVector(GalleryVector(Cell.TryGetField(TEXT("facing"))), Row.Facing))
		{
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>& Portals = Cell.GetArrayField(TEXT("portals"));
		if (Portals.Num() != Row.Portals.Num()) { return false; }
		for (int32 Portal = 0; Portal < Portals.Num(); ++Portal)
		{
			const TArray<TSharedPtr<FJsonValue>>& Entry = Portals[Portal]->AsArray();
			const FDescribedPortal& Actual = Row.Portals[Portal];
			if (!GallerySameVector(GalleryVector(Entry[0]), Actual.Position)) { return false; }
			const bool bBounds = Entry[1]->Type == EJson::Array;
			if (bBounds != Actual.bBounds) { return false; }
			if (bBounds && (!GallerySameVector(GalleryVector(Entry[1]->AsArray()[0]), Actual.Low) || !GallerySameVector(GalleryVector(Entry[1]->AsArray()[1]), Actual.High)))
			{
				return false;
			}
		}
	}
	if (Unique.Num() != Sections.Num()) { return false; }
	for (int32 Index = 0; Index < Sections.Num(); ++Index)
	{
		const FJsonObject& Section = *Sections[Index]->AsObject();
		const TArray<TSharedPtr<FJsonValue>>& Bounds = Section.GetArrayField(TEXT("bounds"));
		if (!GallerySameVector(GalleryVector(Bounds[0]), Unique[Index]->Low) || !GallerySameVector(GalleryVector(Bounds[1]), Unique[Index]->High)) { return false; }
		TArray<FFace> Faces;
		for (const TSharedPtr<FJsonValue>& Value : Section.GetArrayField(TEXT("faces")))
		{
			const TArray<TSharedPtr<FJsonValue>>& Face = Value->AsArray();
			Faces.Add({static_cast<uint32>(Face[0]->AsNumber()), GalleryVector(Face[1]), Face[2]->AsNumber(), Face[3]->AsNumber()});
		}
		if (!SameFaces(Faces, Unique[Index]->Faces)) { return false; }
	}
	return true;
}

// gallery.bank_frame: the bank cell's own X axis, in the block.
static bool BankFrame(TConstArrayView<FRow> Rows, uint32 Seed, FFrame& OutFrame)
{
	const FRow* Bank = Rows.FindByPredicate([Seed](const FRow& Row) { return Row.Cell == Seed; });
	FVector Axis{ForceInit};
	return Bank && Rotate(FVector(1.0, 0.0, 0.0), SpineRotation(Bank->Rotation), Axis) &&
		MakeFrame(WorldPoint(*Bank, FVector(0.0, 0.0, 0.0)), Axis.X, Axis.Y, OutFrame);
}

static int32 GalleryLayoutCells(const FJsonObject& Specification)
{
	return Specification.GetObjectField(TEXT("layout"))->GetArrayField(TEXT("cells")).Num();
}

bool FGalleryLayouts::Load(const FAcOlthoiWideRoomRecipe& Recipe)
{
	// offset.dressed_gallery: the layout with the Sanctuary dressing's keys laid over it.
	const auto Dressed = [&Recipe](const TCHAR* Name, TSharedPtr<FJsonObject>& OutSpecification)
	{
		TSharedPtr<FJsonObject> Dressing;
		if (!ReadJson(Recipe, FString(TEXT("json/profile/")) + Name, OutSpecification) ||
			!ReadJson(Recipe, FString(TEXT("json/sanctuary/")) + Name, Dressing))
		{
			return false;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Dressing->Values) { OutSpecification->SetField(Field.Key, Field.Value); }
		return true;
	};
	return ReadJson(Recipe, TEXT("json/profile/olthoi_single_mouth_gallery"), SingleMouth) &&
		ReadJson(Recipe, TEXT("json/profile/olthoi_offset_gallery"), Offset) && Dressed(TEXT("olthoi_stepped_gallery"), Stepped) &&
		Dressed(TEXT("olthoi_descending_gallery"), Descending);
}

bool FGalleryLayouts::SelectGallery(TConstArrayView<FRow> Rows, uint32 Seed, TArray<TPair<uint32, FString>>& OutGroups) const
{
	OutGroups.Reset();
	if (Rows.Num() != GalleryLayoutCells(*SingleMouth)) { return false; }
	FFrame Frame;
	if (!BankFrame(Rows, Seed, Frame) || !MatchesLayout(Rows, Frame, *SingleMouth->GetObjectField(TEXT("layout")))) { return false; }
	// The original gallery already dresses the core and two returns. Here a
	// null donor requests a fitted solid wall and bank with no mouth cutout.
	const TArray<TSharedPtr<FJsonValue>>& Fit = SingleMouth->GetArrayField(TEXT("fit"));
	for (const FRow& Row : Rows)
	{
		if (!Row.bRoom) { continue; }
		const FVector Position = GalleryRounded(Frame.Local(WorldPoint(Row, FVector(0.0, 0.0, 0.0))));
		// A dict keyed by position: the last entry of a repeated position wins.
		for (int32 Index = Fit.Num() - 1; Index >= 0; --Index)
		{
			const FJsonObject& Item = *Fit[Index]->AsObject();
			if (GalleryVector(Item.TryGetField(TEXT("position"))) == Position)
			{
				FString Group;
				Item.TryGetStringField(TEXT("group"), Group);
				OutGroups.Emplace(Row.Cell, Group);
				break;
			}
		}
	}
	return !OutGroups.IsEmpty();
}

const FJsonObject* FGalleryLayouts::MatchBank(TConstArrayView<FRow> Rows, uint32 Seed, bool bClosedBank, FFrame& OutFrame) const
{
	if (!BankFrame(Rows, Seed, OutFrame)) { return nullptr; }
	TArray<const FJsonObject*> Specifications;
	if (bClosedBank) { Specifications.Add(Descending.Get()); }
	else { Specifications.Append({Offset.Get(), Stepped.Get()}); }
	Specifications.RemoveAll([&Rows](const FJsonObject* Specification) { return GalleryLayoutCells(*Specification) != Rows.Num(); });
	for (const FJsonObject* Specification : Specifications)
	{
		if (MatchesLayout(Rows, OutFrame, *Specification->GetObjectField(TEXT("layout")))) { return Specification; }
	}
	return nullptr;
}

bool FitSingleMouthGallery(TConstArrayView<FRow> Rows, TConstArrayView<TPair<uint32, FString>> Groups, const FFitInputs& Inputs,
	FOwners& OutOwners, FString& OutError)
{
	TArray<const FRow*> Selected;
	for (const FRow& Row : Rows)
	{
		if (Groups.ContainsByPredicate([&Row](const TPair<uint32, FString>& Group) { return Group.Key == Row.Cell; })) { Selected.Add(&Row); }
	}
	if (!FitSurfaceOwners(Rows, Selected, {}, Inputs, OutOwners, OutError)) { return false; }
	for (const TPair<uint32, FString>& Group : Groups) { OutOwners.Find(Group.Key)->ReuseGroup = Group.Value; }
	return true;
}

static bool ContainsPosition(const FJsonObject& Specification, const TCHAR* Field, const FVector& Position)
{
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	return Specification.TryGetArrayField(Field, Items) &&
		Items->ContainsByPredicate([&Position](const TSharedPtr<FJsonValue>& Item) { return GalleryVector(Item) == Position; });
}

// offset.shell_support: the room's native floor and crown polygons, for rays missing the fitted shell.
static TUniquePtr<FSurfaces> ShellSupport(TConstArrayView<FPatch> Patches, const FFrame& Frame)
{
	TUniquePtr<FSurfaces> Support = MakeUnique<FSurfaces>();
	for (const FPatch& Patch : Patches)
	{
		if (Patch.Role != ERole::Floor && Patch.Role != ERole::Crown) { continue; }
		TArray<FVector> Points;
		for (const FVector& Point : Patch.WorldOutline) { Points.Add(Frame.Local(FVector(Point.X, -Point.Y, Point.Z))); }
		TArray<int32> Triangles;
		for (int32 Index = 1; Index + 1 < Points.Num(); ++Index) { Triangles.Append({0, Index, Index + 1}); }
		Support->Append(Patch.Cell, Patch.Role == ERole::Floor ? EKind::Floor : EKind::Crown, Points, Triangles);
	}
	return Support;
}

// offset.organ_seat: the mesh vertex nearest the target and its summed face normal.
static bool OrganSeat(const FMesh& Mesh, const FVector& Target, FVector& OutPoint, FVector& OutNormal)
{
	if (Mesh.Vertices.IsEmpty()) { return false; }
	int32 Index = 0;
	double Nearest = Distance3(Mesh.Vertices[0], Target);
	for (int32 Candidate = 1; Candidate < Mesh.Vertices.Num(); ++Candidate)
	{
		const double Apart = Distance3(Mesh.Vertices[Candidate], Target);
		if (Apart < Nearest) { Nearest = Apart; Index = Candidate; }
	}
	OutPoint = Mesh.Vertices[Index];
	FVector Normal(0.0, 0.0, 0.0);
	for (int32 Start = 0; Start + 2 < Mesh.Triangles.Num(); Start += 3)
	{
		const int32 Face[3] = {Mesh.Triangles[Start], Mesh.Triangles[Start + 1], Mesh.Triangles[Start + 2]};
		if (Face[0] != Index && Face[1] != Index && Face[2] != Index) { continue; }
		const FVector& A = Mesh.Vertices[Face[0]];
		const FVector& B = Mesh.Vertices[Face[1]];
		const FVector& C = Mesh.Vertices[Face[2]];
		Normal = AddPoints(Normal, Cross(SubtractPoints(C, A), SubtractPoints(B, A)));
	}
	return Unit(Normal, OutNormal);
}

// offset.fit_wall_organs: a higher wall mount reveals the plates; its smaller partner lights the bank.
static bool FitWallOrgans(FOwners& Owners, const TMap<uint32, FVector>& Positions, const FJsonObject& Specification, const FJsonObject& Preset,
	FString& OutError)
{
	TArray<TPair<FVector, uint32>> Cells;
	for (const TUniquePtr<FOwner>& Owner : Owners.Items)
	{
		if (!Owner->Groups.Contains(TEXT("wall"))) { continue; }
		const FVector& Position = Positions[Owner->Cell];
		if (TPair<FVector, uint32>* Known = Cells.FindByPredicate([&Position](const TPair<FVector, uint32>& Item) { return Item.Key == Position; }))
		{
			Known->Value = Owner->Cell;
		}
		else { Cells.Emplace(Position, Owner->Cell); }
	}
	const TArray<double> Tint = Numbers(Preset, TEXT("colour"));
	for (const TSharedPtr<FJsonValue>& Value : Specification.GetArrayField(TEXT("wall_organs")))
	{
		const FJsonObject& Mount = *Value->AsObject();
		const FVector Position = GalleryVector(Mount.TryGetField(TEXT("position")));
		const TPair<FVector, uint32>* Cell = Cells.FindByPredicate([&Position](const TPair<FVector, uint32>& Item) { return Item.Key == Position; });
		if (!Cell) { OutError = TEXT("wall organ mount has no fitted wall"); return false; }
		FOwner& Owner = *Owners.Find(Cell->Value);
		struct FMountSpec { const TCHAR* Role; const TCHAR* Target; double Scale; double Power; double Reach; double Offset; };
		static const FMountSpec Specs[2] = {{TEXT("wall"), TEXT("wall"), .88, 130., 805., 104.}, {TEXT("floor"), TEXT("bank"), .72, 88., 685., 32.}};
		for (const FMountSpec& Spec : Specs)
		{
			const FLevels* Levels = Owner.Groups.Find(Spec.Role);
			FSpineLight Light;
			if (!Levels || !OrganSeat((*Levels)[0], GalleryVector(Mount.TryGetField(Spec.Target)), Light.Point, Light.Normal))
			{
				OutError = TEXT("wall organ has no seat");
				return false;
			}
			Light.Colour = FVector(Tint[0], Tint[1], Tint[2]);
			Light.Scale = Spec.Scale;
			Light.Power = Spec.Power;
			Light.Reach = Spec.Reach;
			Light.Falloff = 1.45;
			Light.EmitterOffset = Spec.Offset;
			Owner.SpineLights.Add(Light);
		}
	}
	return true;
}

bool FitOffsetGallery(TConstArrayView<FRow> InRows, const FFrame& Frame, const FJsonObject& Specification, const FFitInputs& Inputs,
	FOwners& OutOwners, FString& OutError)
{
	TMap<uint32, FVector> Positions;
	for (const FRow& Row : InRows) { Positions.Add(Row.Cell, GalleryRounded(Frame.Local(WorldPoint(Row, FVector(0.0, 0.0, 0.0))))); }
	const TArray<TSharedPtr<FJsonValue>>& Corners = Specification.GetArrayField(TEXT("corners"));
	// A dict keyed by position: the last corner at a position wins.
	const auto Corner = [&Corners](const FVector& Position) -> const FJsonObject*
	{
		for (int32 Index = Corners.Num() - 1; Index >= 0; --Index)
		{
			if (GalleryVector(Corners[Index]->AsObject()->TryGetField(TEXT("position"))) == Position) { return Corners[Index]->AsObject().Get(); }
		}
		return nullptr;
	};
	const TArray<TSharedPtr<FJsonValue>>* CrossingField = nullptr;
	const TOptional<FVector> Crossing = Specification.TryGetArrayField(TEXT("crossing"), CrossingField)
		? TOptional<FVector>(GalleryVector(Specification.TryGetField(TEXT("crossing")))) : TOptional<FVector>();
	// The four ramp cheeks in the descending gallery use the tunnel's soffit
	// finish on a vertical wall. Only reinterpret them inside its matched layout.
	TArray<FRow> Rows(InRows);
	for (FRow& Row : Rows)
	{
		if (!ContainsPosition(Specification, TEXT("ramp_cheeks"), Positions[Row.Cell])) { continue; }
		Row.bRoom = true;
		for (uint32& Surface : Row.Surfaces) { if (Surface == TunnelRoofFinish) { Surface = WallFinish; } }
	}
	TArray<uint32> Slopes;
	for (const FRow& Row : Rows)
	{
		if (!Row.bRoom && Row.Faces.ContainsByPredicate([](const FFace& Face)
		{
			return Face.Finish == CaveRampFinish && .8 < Face.Normal.Z && Face.Normal.Z < .9;
		}))
		{
			Slopes.Add(Row.Cell);
		}
	}
	// The sloping arm has the same hive cross-section as the straight tunnel.
	// Fit both halves of its side walls as well as the slanted floor and vault.
	TArray<FRow> FitRows(Rows);
	for (FRow& Row : FitRows)
	{
		if (!Slopes.Contains(Row.Cell)) { continue; }
		for (uint32& Surface : Row.Surfaces)
		{
			Surface = Surface == TunnelWallFinish ? WallFinish : Surface == TunnelRoofFinish ? RoofFinish : Surface;
		}
	}
	TArray<const FRow*> Selected;
	for (const FRow& Row : FitRows)
	{
		if ((Row.bRoom && !(Crossing && Positions[Row.Cell] == *Crossing)) || Slopes.Contains(Row.Cell)) { Selected.Add(&Row); }
	}
	if (!FitSurfaceOwners(FitRows, Selected, Slopes, Inputs, OutOwners, OutError)) { return false; }
	for (const TUniquePtr<FOwner>& Owner : OutOwners.Items)
	{
		const FJsonObject* Donor = Corner(Positions[Owner->Cell]);
		Owner->ReuseGroup = Donor ? Donor->GetStringField(TEXT("group")) : FString();
		Owner->bCentralRoof = ContainsPosition(Specification, TEXT("central_gills"), Positions[Owner->Cell]);
	}
	// Sample heights above the lowest room floor. A bank at the upper landing
	// can be several storeys above the hall, with its own continuous sloped roof.
	TOptional<double> Bottom;
	for (const FRow* Row : Selected)
	{
		if (!Row->bRoom || !Row->Faces.ContainsByPredicate([](const FFace& Face) { return Face.Finish == GroundFinish; })) { continue; }
		const double Height = Row->Position.Z * 100;
		if (!Bottom || Height < *Bottom) { Bottom = Height; }
	}
	FFrame Gallery;
	if (!Bottom || !MakeFrame(FVector(Frame.Origin.X, Frame.Origin.Y, *Bottom), Frame.X.X, Frame.X.Y, Gallery))
	{
		OutError = TEXT("offset gallery has no room floor");
		return false;
	}
	Gallery.Half[0] = Gallery.Half[1] = 1000.;
	// The strand centers stop on our side of the crossing. Their outer rings
	// can sample its original floor where they meet its three existing strands.
	TArray<FRow> RoomRows;
	for (const FRow& Row : Rows) { if (Row.bRoom) { RoomRows.Add(Row); } }
	TArray<FPatch> Patches;
	if (!Describe(RoomRows, {}, Patches, OutError)) { return false; }
	const FJsonObject& Preset = *Inputs.Network->GetObjectField(TEXT("light_preset"));
	{
		const TUniquePtr<FSurfaces> Support = ShellSupport(Patches, Gallery);
		if (!GenerateSpines(OutOwners, Rows, Gallery, *Specification.GetObjectField(TEXT("spines")), Preset, Support.Get(), Inputs, OutError))
		{
			return false;
		}
	}
	if (!FitWallOrgans(OutOwners, Positions, Specification, Preset, OutError)) { return false; }
	for (const TSharedPtr<FJsonValue>& Value : Specification.GetArrayField(TEXT("growth_bays")))
	{
		const FJsonObject& Bay = *Value->AsObject();
		const TArray<double> Center = Numbers(Bay, TEXT("center"));
		const TArray<double> Half = Numbers(Bay, TEXT("half"));
		FFrame Growth;
		if (!MakeFrame(Gallery.World(FVector(Center[0], Center[1], 0.)), Gallery.X.X, Gallery.X.Y, Growth))
		{
			OutError = TEXT("degenerate growth bay frame");
			return false;
		}
		Growth.Half[0] = Half[0];
		Growth.Half[1] = Half[1];
		const TUniquePtr<FSurfaces> Support = ShellSupport(Patches, Growth);
		if (!FitGrowthToFloor(OutOwners, Growth, Support.Get(), Inputs, OutError)) { return false; }
	}
	bool bMound = false;
	if (Specification.TryGetBoolField(TEXT("crossing_mound"), bMound) && bMound && !FitCrossingMound(OutOwners, Gallery, Inputs, OutError))
	{
		return false;
	}
	if (!FitEntrances(OutOwners, Rows, Inputs, OutError, Slopes)) { return false; }
	for (const TUniquePtr<FOwner>& Owner : OutOwners.Items)
	{
		Owner->bSanctuaryCanopy = true;
		const FVector* Position = Positions.Find(Owner->Cell);
		const FJsonObject* Donor = Position ? Corner(*Position) : nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Seat = nullptr;
		if (Donor && Donor->TryGetArrayField(TEXT("gel_seat"), Seat)) { Owner->BankGelSeat = GalleryVector(Donor->TryGetField(TEXT("gel_seat"))); }
	}
	return true;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
