#include "AcWornGarments.h"

#include "AcBridgeLog.h"
#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotMaterial.h"
#include "AcCreaturePilotPayload.h"
#include "AcItemReplacement.h"
#include "Engine/StaticMesh.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Compare.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ReferenceSkeleton.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// The human-order parts the pilot's fit binds (ADR 0045): every humanoid body's first 17 parts.
static constexpr int32 AcWornFitParts = 17;

static bool AcWornParseId(const FString& Text, uint32 Kind, uint32& OutId)
{
	if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x")))
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutId = static_cast<uint32>(FCString::Strtoui64(*Text, nullptr, 16));
	return (OutId >> 24) == Kind;
}

static bool AcWornParseGfxObj(const FString& Text, uint32& OutGfxObj)
{
	if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x")))
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutGfxObj = static_cast<uint32>(FCString::Strtoui64(*Text, nullptr, 16));
	return (OutGfxObj >> 24) == 0x01;
}

// Two garments could both match one body when every part they share draws the same GfxObj in both.
static bool AcWornCouldMatchTogether(const FAcWornGarmentRegistration& First, const FAcWornGarmentRegistration& Second,
	bool& bOutSharePart)
{
	bOutSharePart = false;
	for (const TPair<int32, uint32>& Entry : First.Entries)
	{
		for (const TPair<int32, uint32>& Other : Second.Entries)
		{
			if (Entry.Key == Other.Key)
			{
				bOutSharePart = true;
				if (Entry.Value != Other.Value)
				{
					return false;
				}
			}
		}
	}
	return true;
}

static bool AcWornReadDirectory(const FJsonObject& Row, const FString& Root, bool bLocal, FString& OutDirectory,
	FString& OutError)
{
	if (!Row.TryGetStringField(TEXT("directory"), OutDirectory) || OutDirectory.TrimStartAndEnd().IsEmpty() ||
		(!bLocal && (OutDirectory.Contains(TEXT("/")) || OutDirectory.Contains(TEXT("\\")) ||
		OutDirectory.Contains(TEXT(":")) || OutDirectory.Contains(TEXT("..")))))
	{
		OutError = TEXT("a directory is required, and a promoted one must be a simple name");
		return false;
	}
	OutDirectory = FPaths::IsRelative(OutDirectory) ? FPaths::ConvertRelativePathToFull(Root, OutDirectory) : OutDirectory;
	return true;
}

static bool AcWornReadPieces(const TArray<TSharedPtr<FJsonValue>>& Rows, const FString& Root, bool bLocal,
	TArray<FAcWornPieceRegistration>& Out, FString& OutError)
{
	for (const TSharedPtr<FJsonValue>& Value : Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		const TSharedPtr<FJsonObject>* Textures = nullptr;
		FString GfxText;
		FAcWornPieceRegistration Piece;
		if (!Value || !Value->TryGetObject(Row) || !Row || !(*Row)->TryGetStringField(TEXT("gfxobj"), GfxText) ||
			!AcWornParseId(GfxText, 0x01, Piece.GfxObj) || !(*Row)->TryGetObjectField(TEXT("textures"), Textures) ||
			(*Row)->Values.Num() != 3)
		{
			OutError = TEXT("each piece needs a 0x01 gfxobj, a directory and a textures object");
			return false;
		}
		if (!AcWornReadDirectory(**Row, Root, bLocal, Piece.Directory, OutError))
		{
			return false;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Texture : (*Textures)->Values)
		{
			FString NewText;
			uint32 Old = 0, New = 0;
			if (!AcWornParseId(Texture.Key, 0x05, Old) || !Texture.Value || !Texture.Value->TryGetString(NewText) ||
				!AcWornParseId(NewText, 0x05, New))
			{
				OutError = TEXT("piece textures map 0x05 SurfaceTexture ids to 0x05 ids");
				return false;
			}
			Piece.Textures.Add(Old, New);
		}
		const bool bDuplicate = Out.ContainsByPredicate([&Piece](const FAcWornPieceRegistration& Other)
		{
			return Other.GfxObj == Piece.GfxObj && Other.Textures.OrderIndependentCompareEqual(Piece.Textures);
		});
		if (bDuplicate)
		{
			OutError = FString::Printf(TEXT("two pieces for 0x%08X name one texture set"), Piece.GfxObj);
			return false;
		}
		Out.Add(MoveTemp(Piece));
	}
	return true;
}

bool AcWornGarments::ReadRegistrations(const FString& Json, const FString& Root, bool bLocal, FAcWornCatalog& OutCatalog,
	FString& OutError)
{
	OutCatalog = FAcWornCatalog();
	TArray<FAcWornGarmentRegistration>& Out = OutCatalog.Garments;
	TSharedPtr<FJsonObject> Catalog;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* PieceRows = nullptr;
	double Version = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Catalog) || !Catalog ||
		!Catalog->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
		!Catalog->TryGetArrayField(TEXT("garments"), Rows) ||
		Catalog->Values.Num() != (Catalog->TryGetArrayField(TEXT("pieces"), PieceRows) ? 3 : 2))
	{
		OutError = TEXT("expected version 1, a garments array and an optional pieces array");
		return false;
	}
	if (PieceRows && !AcWornReadPieces(*PieceRows, Root, bLocal, OutCatalog.Pieces, OutError))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		FAcWornGarmentRegistration Garment;
		if (!Value || !Value->TryGetObject(Row) || !Row ||
			!(*Row)->TryGetArrayField(TEXT("entries"), Entries) || (*Row)->Values.Num() != 2 || Entries->IsEmpty())
		{
			OutError = TEXT("each garment needs a directory and a non-empty entries array");
			return false;
		}
		if (!AcWornReadDirectory(**Row, Root, bLocal, Garment.Directory, OutError))
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& EntryValue : *Entries)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			double Part = -1;
			FString GfxText;
			uint32 GfxObj = 0;
			if (!EntryValue || !EntryValue->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Part) ||
				Part < 0 || Part > 255 || Part != FMath::FloorToDouble(Part) || !(*Pair)[1]->TryGetString(GfxText) ||
				!AcWornParseGfxObj(GfxText, GfxObj))
			{
				OutError = TEXT("each entry must be [part, \"0x01xxxxxx\"]");
				return false;
			}
			if (Garment.Entries.ContainsByPredicate([Part](const TPair<int32, uint32>& Seen) { return Seen.Key == static_cast<int32>(Part); }))
			{
				OutError = FString::Printf(TEXT("a garment names part %d twice"), static_cast<int32>(Part));
				return false;
			}
			Garment.Entries.Add({static_cast<int32>(Part), GfxObj});
		}
		Out.Add(MoveTemp(Garment));
	}
	return !AcWornGarments::FindTie(Out, OutError);
}

bool AcWornGarments::FindTie(TConstArrayView<FAcWornGarmentRegistration> Garments, FString& OutError)
{
	for (int32 First = 0; First < Garments.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Garments.Num(); ++Second)
		{
			bool bSharePart = false;
			if (Garments[First].Entries.Num() == Garments[Second].Entries.Num() &&
				AcWornCouldMatchTogether(Garments[First], Garments[Second], bSharePart) && bSharePart)
			{
				OutError = FString::Printf(TEXT("garments %s and %s are the same size, share a part and could match together"),
					*Garments[First].Directory, *Garments[Second].Directory);
				return true;
			}
		}
	}
	return false;
}

int32 AcWornGarments::SelectPiece(TConstArrayView<FAcWornPieceRegistration> Pieces, uint32 GfxObj,
	TConstArrayView<uint32> PartTextures, const TMap<uint32, uint32>& Retarget)
{
	// Only the overrides on textures this GfxObj draws say which material it shows: the object's others belong to
	// its other parts.
	TMap<uint32, uint32> OnPart;
	for (const TPair<uint32, uint32>& Override : Retarget)
	{
		if (PartTextures.Contains(Override.Key))
		{
			OnPart.Add(Override.Key, Override.Value);
		}
	}
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		if (Pieces[Index].GfxObj == GfxObj && AcItemReplacement::DrawsTextureSet(OnPart, Pieces[Index].Textures))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

TArray<int32> AcWornGarments::Match(TConstArrayView<FAcWornGarmentRegistration> Garments, TConstArrayView<uint32> PartGfx)
{
	TArray<int32> Candidates;
	for (int32 Index = 0; Index < Garments.Num(); ++Index)
	{
		const bool bComplete = Algo::AllOf(Garments[Index].Entries, [PartGfx](const TPair<int32, uint32>& Entry)
		{
			return PartGfx.IsValidIndex(Entry.Key) && PartGfx[Entry.Key] == Entry.Value;
		});
		if (bComplete)
		{
			Candidates.Add(Index);
		}
	}
	Candidates.StableSort([&Garments](int32 Left, int32 Right) { return Garments[Left].Entries.Num() > Garments[Right].Entries.Num(); });
	TArray<int32> Chosen;
	TSet<int32> Reserved;
	for (const int32 Index : Candidates)
	{
		const bool bFree = !Algo::AnyOf(Garments[Index].Entries, [&Reserved](const TPair<int32, uint32>& Entry)
		{
			return Reserved.Contains(Entry.Key);
		});
		if (bFree)
		{
			Chosen.Add(Index);
			for (const TPair<int32, uint32>& Entry : Garments[Index].Entries)
			{
				Reserved.Add(Entry.Key);
			}
		}
	}
	return Chosen;
}

// A point on a garment arm segment moved onto the body's own (FAcWornPartWidening FromStart..FromEnd onto
// ToStart..ToEnd): turned with the segment, stretched along it between its joints, and carried unstretched past them
// (a puffed shoulder above, a cuff below), so the sleeve keeps its overhangs. A degenerate segment leaves it.
static bool AcWornRemapFrame(const FAcWornPartWidening& Segment, FVector& OutFromAxis, double& OutFromLength, FQuat& OutTurn,
	double& OutStretch)
{
	const FVector From = Segment.FromEnd - Segment.FromStart;
	const FVector To = Segment.ToEnd - Segment.ToStart;
	OutFromLength = From.Size();
	const double ToLength = To.Size();
	if (OutFromLength < UE_KINDA_SMALL_NUMBER || ToLength < UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}
	OutFromAxis = From / OutFromLength;
	OutTurn = FQuat::FindBetweenNormals(OutFromAxis, To / ToLength);
	OutStretch = ToLength / OutFromLength;
	return true;
}

static FVector AcWornRemapPoint(const FAcWornPartWidening& Segment, const FVector& Position)
{
	FVector FromAxis;
	double FromLength = 0.0, Stretch = 1.0;
	FQuat Turn;
	if (!AcWornRemapFrame(Segment, FromAxis, FromLength, Turn, Stretch))
	{
		return Position;
	}
	const FVector Offset = Position - Segment.FromStart;
	const double Along = FVector::DotProduct(Offset, FromAxis);
	const double ToLength = FromLength * Stretch;
	const double Mapped = Along < 0.0 ? Along : Along > FromLength ? ToLength + (Along - FromLength) : Along * Stretch;
	return Segment.ToStart + Mapped * Turn.RotateVector(FromAxis) + Turn.RotateVector(Offset - Along * FromAxis);
}

// A tangent or normal at Position under the same remap: turned with the segment, and between its joints, where the
// remap stretches along the segment, a tangent's component along it stretched with it and a normal's by the inverse,
// so the normal stays perpendicular to the stretched surface.
static FVector AcWornRemapDirection(const FAcWornPartWidening& Segment, const FVector& Position, const FVector& Direction,
	bool bNormal)
{
	FVector FromAxis;
	double FromLength = 0.0, Stretch = 1.0;
	FQuat Turn;
	if (!AcWornRemapFrame(Segment, FromAxis, FromLength, Turn, Stretch))
	{
		return Direction;
	}
	const double Along = FVector::DotProduct(Position - Segment.FromStart, FromAxis);
	const double Factor = Along < 0.0 || Along > FromLength ? 1.0 : bNormal ? 1.0 / Stretch : Stretch;
	return Turn.RotateVector(Direction + (Factor - 1.0) * FVector::DotProduct(Direction, FromAxis) * FromAxis).GetSafeNormal();
}

// A garment vertex as the fit poses it, each influence remapped onto the body's arm joints first when Remaps (indexed
// by part, MeasureWidening's) remaps its part, as Bake does, but not widened; and the part most of its weight rides.
// False when one of its bones rides no part (Bake refuses the garment then).
static bool AcWornPoseVertex(const FAcRuntimeSkinnedVertex& Source, TConstArrayView<FTransform> AuthoredRest,
	TConstArrayView<FTransform> Fitted, TConstArrayView<int32> BoneParts, TConstArrayView<FAcWornPartWidening> Remaps,
	FVector& OutPosition, int32& OutPart)
{
	OutPosition = FVector::ZeroVector;
	OutPart = INDEX_NONE;
	TMap<int32, float, TInlineSetAllocator<4>> PartWeights;
	float Heaviest = 0.0f;
	for (int32 Influence = 0; Influence < 4; ++Influence)
	{
		const float Weight = Source.BoneWeights[Influence];
		const int32 Bone = Source.InfluenceBone(Influence);
		if (Weight <= 0.0f)
		{
			continue;
		}
		if (!AuthoredRest.IsValidIndex(Bone) || !Fitted.IsValidIndex(Bone) || !BoneParts.IsValidIndex(Bone) || BoneParts[Bone] < 0)
		{
			return false;
		}
		const int32 Part = BoneParts[Bone];
		FVector Position = Fitted[Bone].TransformPosition(AuthoredRest[Bone].InverseTransformPosition(FVector(Source.Position)));
		if (Remaps.IsValidIndex(Part) && Remaps[Part].bRemap)
		{
			Position = AcWornRemapPoint(Remaps[Part], Position);
		}
		OutPosition += Weight * Position;
		const float PartWeight = PartWeights.FindOrAdd(Part) += Weight;
		if (PartWeight > Heaviest)
		{
			Heaviest = PartWeight;
			OutPart = Part;
		}
	}
	return OutPart != INDEX_NONE;
}

// A point or a direction widened across its part by Scale (its factors at the point's height): Width and Depth
// components scaled about Center, the length along the part untouched. A normal takes the inverse factors, so it stays
// perpendicular to the widened surface.
static FVector AcWornWidenPoint(const FAcWornPartWidening& Widening, const FVector2D& Scale, const FVector& Position)
{
	const FVector Offset = Position - Widening.Center;
	return Position + (Scale.X - 1.0) * FVector::DotProduct(Offset, Widening.Width) * Widening.Width +
		(Scale.Y - 1.0) * FVector::DotProduct(Offset, Widening.Depth) * Widening.Depth;
}

static FVector AcWornWidenDirection(const FAcWornPartWidening& Widening, const FVector2D& Scale, const FVector& Direction,
	bool bNormal)
{
	const double WidthFactor = bNormal ? 1.0 / Scale.X : Scale.X;
	const double DepthFactor = bNormal ? 1.0 / Scale.Y : Scale.Y;
	return (Direction + (WidthFactor - 1.0) * FVector::DotProduct(Direction, Widening.Width) * Widening.Width +
		(DepthFactor - 1.0) * FVector::DotProduct(Direction, Widening.Depth) * Widening.Depth).GetSafeNormal();
}

bool FAcWornPartWidths::IsMeasured() const
{
	return Algo::AnyOf(Slices, [](const FVector2D& Slice) { return Slice.X > 0.0 && Slice.Y > 0.0; });
}

bool FAcWornPartWidening::IsIdentity() const
{
	return Algo::AllOf(Scale, [](const FVector2D& Slice) { return Slice.Equals(FVector2D::UnitVector, UE_KINDA_SMALL_NUMBER); }) &&
		Shift.IsNearlyZero(1.e-3) && !bRemap;
}

FVector2D FAcWornPartWidening::ScaleAt(const FVector& Position) const
{
	constexpr int32 Count = FAcWornPartWidths::SliceCount;
	// Each slice's factors hold at its middle and blend linearly to the next; past the end slices they hold.
	const double Along01 = Length > 0.0 ? (FVector::DotProduct(Position - Center, Along) - Start) / Length : 0.5;
	const double Slice = FMath::Clamp(Along01 * Count - 0.5, 0.0, static_cast<double>(Count - 1));
	const int32 Lower = FMath::Min(FMath::FloorToInt32(Slice), Count - 1);
	const int32 Upper = FMath::Min(Lower + 1, Count - 1);
	return FMath::Lerp(Scale[Lower], Scale[Upper], Slice - Lower);
}

// The trunk and limb parts a garment widens on, each with the role its length runs toward (RoleCount: up the body).
using EAcWornRole = FAcCreaturePilotLayout::ERole;
static constexpr EAcWornRole AcWornSpans[][2] = {
	{EAcWornRole::Pelvis, EAcWornRole::RoleCount}, {EAcWornRole::Chest, EAcWornRole::RoleCount},
	{EAcWornRole::LeftArm, EAcWornRole::LeftForeArm}, {EAcWornRole::LeftForeArm, EAcWornRole::LeftHand},
	{EAcWornRole::RightArm, EAcWornRole::RightForeArm}, {EAcWornRole::RightForeArm, EAcWornRole::RightHand},
	{EAcWornRole::LeftUpLeg, EAcWornRole::LeftLeg}, {EAcWornRole::LeftLeg, EAcWornRole::LeftFoot},
	{EAcWornRole::RightUpLeg, EAcWornRole::RightLeg}, {EAcWornRole::RightLeg, EAcWornRole::RightFoot},
};

// A span's part and its frame: the joint it hangs from, its length (up the body for the trunk, toward the next joint for
// a limb), side to side across it (the rig's X, left at -X; a limb held level along X takes Y instead) and front to back.
static int32 AcWornSpanFrame(const EAcWornRole (&Span)[2], TConstArrayView<FTransform> PartBinds, FVector& OutOrigin,
	FVector& OutAlong, FVector& OutWidth, FVector& OutDepth)
{
	const FAcCreaturePilotLayout& Human = FAcCreaturePilotLayout::Human();
	const int32 Part = Human.Parts[Span[0]];
	OutOrigin = PartBinds[Part].GetLocation();
	OutAlong = FVector::ZAxisVector;
	if (Span[1] != EAcWornRole::RoleCount)
	{
		OutAlong = (PartBinds[Human.Parts[Span[1]]].GetLocation() - OutOrigin).GetSafeNormal(UE_KINDA_SMALL_NUMBER, FVector::ZAxisVector);
	}
	OutWidth = FVector::XAxisVector - FVector::DotProduct(FVector::XAxisVector, OutAlong) * OutAlong;
	if (OutWidth.SizeSquared() < 0.1)
	{
		OutWidth = FVector::YAxisVector - FVector::DotProduct(FVector::YAxisVector, OutAlong) * OutAlong;
	}
	OutWidth.Normalize();
	OutDepth = FVector::CrossProduct(OutAlong, OutWidth).GetSafeNormal();
	return Part;
}

TArray<FAcWornPartWidths> AcWornGarments::MeasureRetailWidths(const TBitArray<>& Covered, TConstArrayView<FTransform> PartBinds,
	TConstArrayView<FVector3f> PartScales, TConstArrayView<const FAcRuntimeStaticMeshData*> RetailParts)
{
	constexpr int32 Count = FAcWornPartWidths::SliceCount;
	TArray<FAcWornPartWidths> Out;
	Out.SetNum(PartBinds.Num());
	if (PartBinds.Num() < AcWornFitParts)
	{
		return Out;
	}
	for (const EAcWornRole (&Span)[2] : AcWornSpans)
	{
		FVector Origin, Along, Width, Depth;
		const int32 Part = AcWornSpanFrame(Span, PartBinds, Origin, Along, Width, Depth);
		const FAcRuntimeStaticMeshData* Retail = RetailParts.IsValidIndex(Part) ? RetailParts[Part] : nullptr;
		if (!Covered.IsValidIndex(Part) || !Covered[Part] || !Retail || Retail->Vertices.Num() < 3)
		{
			continue;
		}
		// The part's vertices in the fit's space, as (along, across, front to back) from its joint.
		const FTransform& Bind = PartBinds[Part];
		const FVector3f Scale = PartScales.IsValidIndex(Part) ? PartScales[Part] : FVector3f(1.0f);
		TArray<FVector> Local;
		Local.Reserve(Retail->Vertices.Num());
		double Start = TNumericLimits<double>::Max(), End = TNumericLimits<double>::Lowest();
		for (const FAcRuntimeStaticMeshVertex& Vertex : Retail->Vertices)
		{
			const FVector Offset = Bind.TransformPosition(FVector(Vertex.Position * Scale)) - Origin;
			const FVector Point(FVector::DotProduct(Offset, Along), FVector::DotProduct(Offset, Width), FVector::DotProduct(Offset, Depth));
			Local.Add(Point);
			Start = FMath::Min(Start, Point.X);
			End = FMath::Max(End, Point.X);
		}
		FAcWornPartWidths& Widths = Out[Part];
		Widths.Start = Start;
		Widths.Length = End - Start;
		if (Widths.Length < 1.0)
		{
			Widths = FAcWornPartWidths();
			continue;
		}
		// Where the retail piece sits on its joint: the middle of its box.
		FBox Bounds(ForceInit);
		for (const FVector& Point : Local)
		{
			Bounds += Point;
		}
		Widths.Center = Bounds.GetCenter();
		// Each slice is the part's outline at the middle of its share of the length: where its triangles cross that
		// plane (retail parts are low-poly, so their vertices rarely lie near it). Without triangles, the vertices in the
		// slice's share.
		const TArray<uint32>& Indices = Retail->Indices;
		for (int32 Slice = 0; Slice < Count; ++Slice)
		{
			const double Plane = Start + (Slice + 0.5) / Count * Widths.Length;
			FBox2D Box(ForceInit);
			for (int32 Corner = 0; Corner + 2 < Indices.Num(); Corner += 3)
			{
				for (int32 Edge = 0; Edge < 3; ++Edge)
				{
					const uint32 From = Indices[Corner + Edge], To = Indices[Corner + (Edge + 1) % 3];
					if (!Local.IsValidIndex(From) || !Local.IsValidIndex(To))
					{
						continue;
					}
					const FVector& A = Local[From];
					const FVector& B = Local[To];
					if ((A.X - Plane) * (B.X - Plane) > 0.0 || A.X == B.X)
					{
						continue;
					}
					const FVector Crossing = FMath::Lerp(A, B, (Plane - A.X) / (B.X - A.X));
					Box += FVector2D(Crossing.Y, Crossing.Z);
				}
			}
			if (!Box.bIsValid)
			{
				const double Low = Start + static_cast<double>(Slice) / Count * Widths.Length;
				const double High = Start + static_cast<double>(Slice + 1) / Count * Widths.Length;
				for (const FVector& Point : Local)
				{
					if (Point.X >= Low && Point.X <= High)
					{
						Box += FVector2D(Point.Y, Point.Z);
					}
				}
			}
			Widths.Slices[Slice] = Box.bIsValid ? Box.GetSize() : FVector2D::ZeroVector;
		}
	}
	return Out;
}

TArray<FAcWornPartWidening> AcWornGarments::MeasureWidening(const FAcRuntimeSkeletalMeshData& Authored,
	TConstArrayView<FTransform> AuthoredRest, TConstArrayView<FTransform> Fitted, TConstArrayView<int32> BoneParts,
	TConstArrayView<FTransform> PartBinds, TConstArrayView<FAcWornPartWidths> Widths,
	TConstArrayView<FAcWornPartWidths> ReferenceWidths, bool bWiden, bool bPlace)
{
	constexpr int32 Count = FAcWornPartWidths::SliceCount;
	TArray<FAcWornPartWidening> Out;
	Out.SetNum(PartBinds.Num());
	if (PartBinds.Num() < AcWornFitParts)
	{
		return Out;
	}
	const FAcCreaturePilotLayout& Human = FAcCreaturePilotLayout::Human();
	// The garment bone where a part starts: the first riding Part whose parent rides ParentPart.
	auto JointBone = [&Authored, &BoneParts](int32 Part, int32 ParentPart)
	{
		for (int32 Bone = 0; Bone < Authored.Bones.Num() && Bone < BoneParts.Num(); ++Bone)
		{
			const int32 Parent = Authored.Bones[Bone].ParentIndex;
			if (BoneParts[Bone] == Part && BoneParts.IsValidIndex(Parent) && BoneParts[Parent] == ParentPart)
			{
				return Bone;
			}
		}
		return static_cast<int32>(INDEX_NONE);
	};
	// An arm's garment came from a mannequin whose elbow is not AC's (the robe's sits 7.6 cm above it), and the fit keeps
	// its bone lengths, so it bends the garment's elbow back to reach AC's wrist. Each arm segment of the garment, its
	// joint to its next joint as fitted, is remapped onto AC's own: both segments then fold at AC's elbow, as the
	// animation bends it, and meet there, so the sleeve stays whole.
	if (bPlace)
	{
		using ERole = FAcCreaturePilotLayout::ERole;
		static constexpr ERole Chains[][4] = {
			{ERole::Chest, ERole::LeftArm, ERole::LeftForeArm, ERole::LeftHand},
			{ERole::Chest, ERole::RightArm, ERole::RightForeArm, ERole::RightHand},
		};
		for (const ERole (&Chain)[4] : Chains)
		{
			int32 Joints[3];
			bool bFound = true;
			for (int32 Link = 0; Link < 3; ++Link)
			{
				Joints[Link] = JointBone(Human.Parts[Chain[Link + 1]], Human.Parts[Chain[Link]]);
				bFound &= Fitted.IsValidIndex(Joints[Link]);
			}
			if (!bFound)
			{
				continue;
			}
			for (int32 Link = 0; Link < 2; ++Link)
			{
				FAcWornPartWidening& Segment = Out[Human.Parts[Chain[Link + 1]]];
				Segment.bRemap = true;
				Segment.FromStart = Fitted[Joints[Link]].GetLocation();
				Segment.FromEnd = Fitted[Joints[Link + 1]].GetLocation();
				Segment.ToStart = PartBinds[Human.Parts[Chain[Link + 1]]].GetLocation();
				Segment.ToEnd = PartBinds[Human.Parts[Chain[Link + 2]]].GetLocation();
			}
		}
	}
	if (ReferenceWidths.IsEmpty())
	{
		return Out;
	}
	TArray<FVector> Posed;
	TArray<int32> PosedParts;
	Posed.Reserve(Authored.Vertices.Num());
	PosedParts.Reserve(Authored.Vertices.Num());
	for (const FAcRuntimeSkinnedVertex& Source : Authored.Vertices)
	{
		FVector Position = FVector::ZeroVector;
		int32 Part = INDEX_NONE;
		if (AcWornPoseVertex(Source, AuthoredRest, Fitted, BoneParts, Out, Position, Part))
		{
			Posed.Add(Position);
			PosedParts.Add(Part);
		}
	}
	auto Factor = [](double Extent, double ReferenceExtent)
	{
		if (Extent <= 0.0 || ReferenceExtent <= 0.0)
		{
			return 1.0;
		}
		const double Ratio = Extent / ReferenceExtent;
		return Ratio >= MinWidening ? FMath::Min(Ratio, MaxWidening) : 1.0;
	};
	for (const EAcWornRole (&Span)[2] : AcWornSpans)
	{
		FVector Origin, Along, Width, Depth;
		const int32 Part = AcWornSpanFrame(Span, PartBinds, Origin, Along, Width, Depth);
		if (!Widths.IsValidIndex(Part) || Widths[Part].Length <= 0.0 || !ReferenceWidths.IsValidIndex(Part) ||
			!ReferenceWidths[Part].IsMeasured())
		{
			continue;
		}
		FAcWornPartWidening& Widening = Out[Part];
		// Slice by slice along the part, so a waist that is wider here than on the reference body widens more than a
		// chest that is not: the garment takes this body's outline, not only its size.
		for (int32 Slice = 0; bWiden && Slice < Count; ++Slice)
		{
			const FVector2D& Here = Widths[Part].Slices[Slice];
			const FVector2D& There = ReferenceWidths[Part].Slices[Slice];
			Widening.Scale[Slice] = FVector2D(Factor(Here.X, There.X), Factor(Here.Y, There.Y));
		}
		// Then the part shifts across itself (never along it, so it keeps covering its joints) by where this body's
		// retail piece sits on its joint against the reference's.
		if (bPlace)
		{
			const FVector Offset = Widths[Part].Center - ReferenceWidths[Part].Center;
			Widening.Shift = (Offset.Y * Width + Offset.Z * Depth).GetClampedToMaxSize(MaxPlacementShiftCm);
		}
		// About the garment's own middle across the part, so widening never shifts it off the body.
		FBox2D GarmentBox(ForceInit);
		for (int32 Index = 0; Index < Posed.Num(); ++Index)
		{
			if (PosedParts[Index] == Part)
			{
				const FVector Offset = Posed[Index] - Origin;
				GarmentBox += FVector2D(FVector::DotProduct(Offset, Width), FVector::DotProduct(Offset, Depth));
			}
		}
		if (!GarmentBox.bIsValid)
		{
			const bool bRemap = Widening.bRemap;
			Widening = FAcWornPartWidening();
			Widening.bRemap = bRemap;
			continue;
		}
		const FVector2D Middle = GarmentBox.GetCenter();
		Widening.Center = Origin + Middle.X * Width + Middle.Y * Depth;
		Widening.Width = Width;
		Widening.Depth = Depth;
		Widening.Along = Along;
		Widening.Start = Widths[Part].Start;
		Widening.Length = Widths[Part].Length;
	}
	return Out;
}

// A JSON array of Count numbers, each at least Minimum.
static bool AcWornReadNumbers(const TSharedPtr<FJsonValue>& Value, int32 Count, double Minimum, double* OutNumbers)
{
	const TArray<TSharedPtr<FJsonValue>>* Numbers = nullptr;
	if (!Value || !Value->TryGetArray(Numbers) || Numbers->Num() != Count)
	{
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!(*Numbers)[Index] || !(*Numbers)[Index]->TryGetNumber(OutNumbers[Index]) || OutNumbers[Index] < Minimum)
		{
			return false;
		}
	}
	return true;
}

bool AcWornGarments::ReadWidths(const FString& Json, TArray<FAcWornPartWidths>& OutWidths, FString& OutError)
{
	OutWidths.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedPtr<FJsonObject>* Parts = nullptr;
	double Version = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root ||
		!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 || !Root->TryGetObjectField(TEXT("parts"), Parts))
	{
		OutError = TEXT("expected version 1 and a parts object");
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*Parts)->Values)
	{
		const TSharedPtr<FJsonObject>* Fields = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Slices = nullptr;
		const int32 Part = Entry.Key.IsNumeric() ? FCString::Atoi(*Entry.Key) : INDEX_NONE;
		FAcWornPartWidths Widths;
		double Center[3] = {};
		bool bValid = Part >= 0 && Part <= 255 && Entry.Value && Entry.Value->TryGetObject(Fields) &&
			(*Fields)->TryGetArrayField(TEXT("slices"), Slices) && Slices->Num() == FAcWornPartWidths::SliceCount &&
			AcWornReadNumbers((*Fields)->TryGetField(TEXT("center")), 3, -TNumericLimits<double>::Max(), Center);
		for (int32 Slice = 0; bValid && Slice < FAcWornPartWidths::SliceCount; ++Slice)
		{
			double Pair[2] = {};
			bValid = AcWornReadNumbers((*Slices)[Slice], 2, 0.0, Pair);
			Widths.Slices[Slice] = FVector2D(Pair[0], Pair[1]);
		}
		Widths.Center = FVector(Center[0], Center[1], Center[2]);
		if (!bValid || !Widths.IsMeasured())
		{
			OutError = FString::Printf(TEXT("part %s must have %d slices of [width, depth] and a center"), *Entry.Key,
				FAcWornPartWidths::SliceCount);
			OutWidths.Reset();
			return false;
		}
		if (OutWidths.Num() <= Part)
		{
			OutWidths.SetNum(Part + 1);
		}
		OutWidths[Part] = Widths;
	}
	return true;
}

FString AcWornGarments::WriteWidths(uint32 SetupId, TConstArrayView<FAcWornPartWidths> Widths)
{
	FString Parts;
	for (int32 Part = 0; Part < Widths.Num(); ++Part)
	{
		const FAcWornPartWidths& Measured = Widths[Part];
		if (!Measured.IsMeasured())
		{
			continue;
		}
		FString Slices;
		for (const FVector2D& Slice : Measured.Slices)
		{
			Slices += FString::Printf(TEXT("%s[%.1f, %.1f]"), Slices.IsEmpty() ? TEXT("") : TEXT(", "), Slice.X, Slice.Y);
		}
		Parts += FString::Printf(TEXT("%s\n    \"%d\": {\"slices\": [%s], \"center\": [%.1f, %.1f, %.1f]}"),
			Parts.IsEmpty() ? TEXT("") : TEXT(","), Part, *Slices, Measured.Center.X, Measured.Center.Y, Measured.Center.Z);
	}
	return FString::Printf(TEXT("{\n  \"version\": 1,\n  \"setup\": \"0x%08X\",\n  \"parts\": {%s\n  }\n}\n"), SetupId, *Parts);
}

bool AcWornGarments::Bake(const FAcRuntimeSkeletalMeshData& Authored, TConstArrayView<FTransform> AuthoredRest,
	TConstArrayView<FTransform> Fitted, TConstArrayView<int32> BoneParts, const TBitArray<>& Covered,
	TConstArrayView<FAcWornPartWidening> Widening, const FTransform& RootBind, int32 MaterialSlot,
	FAcRuntimeSkeletalMeshData& InOutOutfit, FString& OutError)
{
	const int32 BoneCount = Authored.Bones.Num();
	if (AuthoredRest.Num() != BoneCount || Fitted.Num() != BoneCount || BoneParts.Num() != BoneCount)
	{
		OutError = TEXT("garment fit does not match its bones");
		return false;
	}
	const int32 RigParts = InOutOutfit.Bones.Num() - 1;
	TArray<FAcRuntimeSkinnedVertex> Posed;
	TArray<int32> Dominant;
	Posed.Reserve(Authored.Vertices.Num());
	Dominant.Reserve(Authored.Vertices.Num());
	for (const FAcRuntimeSkinnedVertex& Source : Authored.Vertices)
	{
		FVector Position = FVector::ZeroVector, Normal = FVector::ZeroVector, Tangent = FVector::ZeroVector;
		TMap<int32, float, TInlineSetAllocator<4>> PartWeights;
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			const float Weight = Source.BoneWeights[Influence];
			const int32 Bone = Source.InfluenceBone(Influence);
			if (Weight <= 0.0f)
			{
				continue;
			}
			if (!AuthoredRest.IsValidIndex(Bone) || BoneParts[Bone] < 0 || BoneParts[Bone] >= RigParts)
			{
				OutError = TEXT("garment vertex rides a bone with no rig part");
				return false;
			}
			const FTransform& From = AuthoredRest[Bone];
			const FTransform& To = Fitted[Bone];
			FVector InfluencePosition = To.TransformPosition(From.InverseTransformPosition(FVector(Source.Position)));
			FVector InfluenceNormal = To.TransformVectorNoScale(From.InverseTransformVectorNoScale(FVector(Source.TangentZ)));
			FVector InfluenceTangent = To.TransformVectorNoScale(From.InverseTransformVectorNoScale(FVector(Source.TangentX)));
			// Each influence widens by its own part, so a vertex blended across a joint blends the two widenings.
			if (Widening.IsValidIndex(BoneParts[Bone]) && !Widening[BoneParts[Bone]].IsIdentity())
			{
				const FAcWornPartWidening& PartWidening = Widening[BoneParts[Bone]];
				if (PartWidening.bRemap)
				{
					InfluenceNormal = AcWornRemapDirection(PartWidening, InfluencePosition, InfluenceNormal, true);
					InfluenceTangent = AcWornRemapDirection(PartWidening, InfluencePosition, InfluenceTangent, false);
					InfluencePosition = AcWornRemapPoint(PartWidening, InfluencePosition);
				}
				const FVector2D Scale = PartWidening.ScaleAt(InfluencePosition);
				InfluencePosition = AcWornWidenPoint(PartWidening, Scale, InfluencePosition) + PartWidening.Shift;
				InfluenceNormal = AcWornWidenDirection(PartWidening, Scale, InfluenceNormal, true);
				InfluenceTangent = AcWornWidenDirection(PartWidening, Scale, InfluenceTangent, false);
			}
			Position += Weight * InfluencePosition;
			Normal += Weight * InfluenceNormal;
			Tangent += Weight * InfluenceTangent;
			PartWeights.FindOrAdd(BoneParts[Bone]) += Weight;
		}
		if (PartWeights.IsEmpty())
		{
			OutError = TEXT("garment vertex has no weight");
			return false;
		}
		PartWeights.ValueSort([](float Left, float Right) { return Left > Right; });
		FAcRuntimeSkinnedVertex& Vertex = Posed.AddDefaulted_GetRef();
		Vertex.Position = FVector3f(RootBind.TransformPosition(Position));
		Vertex.TangentZ = FVector3f(RootBind.TransformVectorNoScale(Normal).GetSafeNormal());
		Vertex.TangentX = FVector3f(RootBind.TransformVectorNoScale(Tangent).GetSafeNormal());
		Vertex.TangentSign = Source.TangentSign;
		Vertex.UV = Source.UV;
		float Total = 0.0f;
		int32 Slot = 0;
		for (const TPair<int32, float>& Pair : PartWeights)
		{
			if (Slot == 4)
			{
				break;
			}
			Total += Pair.Value;
			++Slot;
		}
		Slot = 0;
		for (const TPair<int32, float>& Pair : PartWeights)
		{
			if (Slot == 4)
			{
				break;
			}
			const uint16 Bone = static_cast<uint16>(Pair.Key + 1);
			if (Slot == 0)
			{
				Vertex.BoneIndex = Bone;
			}
			else
			{
				Vertex.AdditionalBoneIndices[Slot - 1] = Bone;
			}
			Vertex.BoneWeights[Slot] = Pair.Value / Total;
			++Slot;
		}
		for (; Slot < 4; ++Slot)
		{
			Vertex.BoneWeights[Slot] = 0.0f;
		}
		Dominant.Add(PartWeights.begin()->Key);
	}
	// Keep the triangles that sit on the parts the garment replaces; remap the vertices they use.
	const int32 BaseVertex = InOutOutfit.Vertices.Num();
	const int32 BaseIndex = InOutOutfit.Indices.Num();
	TArray<int32> Remap;
	Remap.Init(INDEX_NONE, Posed.Num());
	auto OnCovered = [&Covered, &Dominant](uint32 Index)
	{
		return Covered.IsValidIndex(Dominant[Index]) && Covered[Dominant[Index]];
	};
	for (int32 Corner = 0; Corner + 2 < Authored.Indices.Num(); Corner += 3)
	{
		const uint32 A = Authored.Indices[Corner], B = Authored.Indices[Corner + 1], C = Authored.Indices[Corner + 2];
		if (!Posed.IsValidIndex(A) || !Posed.IsValidIndex(B) || !Posed.IsValidIndex(C))
		{
			OutError = TEXT("garment index out of range");
			return false;
		}
		// A triangle wholly on parts the garment does not replace is the mannequin's (its head, its hands); one
		// with any corner on a covered part is the garment's own edge (a cuff or collar weighted toward the hand
		// or the neck), kept so the garment meets the wearer's own pieces.
		if (!OnCovered(A) && !OnCovered(B) && !OnCovered(C))
		{
			continue;
		}
		for (const uint32 Index : {A, B, C})
		{
			if (Remap[Index] == INDEX_NONE)
			{
				Remap[Index] = InOutOutfit.Vertices.Add(Posed[Index]);
			}
			InOutOutfit.Indices.Add(static_cast<uint32>(Remap[Index]));
		}
	}
	const int32 Kept = InOutOutfit.Indices.Num() - BaseIndex;
	if (Kept == 0)
	{
		OutError = TEXT("no garment triangle sits on the parts it replaces");
		return false;
	}
	InOutOutfit.Sections.Add({0u, static_cast<uint32>(BaseIndex), static_cast<uint32>(Kept), MaterialSlot, INDEX_NONE});
	UE_LOG(LogAcCharacter, Verbose, TEXT("Worn garment baked: %d of %d triangles kept, %d vertices"),
		Kept / 3, Authored.Indices.Num() / 3, InOutOutfit.Vertices.Num() - BaseVertex);
	return true;
}

FAcRuntimeStaticMeshData AcWornGarments::PartSubMesh(const FAcRuntimeSkeletalMeshData& Outfit,
	const FAcRuntimeSkeletalMeshSection& Section, int32 Part, const FTransform& Bind, const FVector3f& Scale)
{
	FAcRuntimeStaticMeshData Mesh;
	const FTransform3f PartBind(Bind);
	const FVector3f SafeScale(FMath::Max(Scale.X, UE_KINDA_SMALL_NUMBER), FMath::Max(Scale.Y, UE_KINDA_SMALL_NUMBER),
		FMath::Max(Scale.Z, UE_KINDA_SMALL_NUMBER));
	TMap<uint32, uint32> Remap;
	const uint32 End = FMath::Min<uint32>(Section.FirstIndex + Section.IndexCount, static_cast<uint32>(Outfit.Indices.Num()));
	for (uint32 Corner = Section.FirstIndex; Corner + 2 < End; Corner += 3)
	{
		const uint32 First = Outfit.Indices[Corner];
		if (!Outfit.Vertices.IsValidIndex(First) || Outfit.Vertices[First].BoneIndex != static_cast<uint16>(Part + 1))
		{
			continue;
		}
		for (int32 Offset = 0; Offset < 3; ++Offset)
		{
			const uint32 Index = Outfit.Indices[Corner + Offset];
			uint32* Mapped = Remap.Find(Index);
			if (!Mapped)
			{
				const FAcRuntimeSkinnedVertex& Source = Outfit.Vertices[Index];
				FAcRuntimeStaticMeshVertex& Vertex = Mesh.Vertices.AddDefaulted_GetRef();
				// The garment is fitted to the joints, which sit where the scaled parts meet, so in the part's frame it
				// wraps the scaled part (the outfit draws Bind(GfxObj vertex * Scale)); undoing the scale lands it on the
				// GfxObj's own vertices.
				Vertex.Position = PartBind.InverseTransformPosition(Source.Position) / SafeScale;
				Vertex.Normal = PartBind.InverseTransformVector(Source.TangentZ).GetSafeNormal();
				Vertex.Uv = Source.UV;
				Mapped = &Remap.Add(Index, static_cast<uint32>(Mesh.Vertices.Num() - 1));
			}
			Mesh.Indices.Add(*Mapped);
		}
	}
	if (!Mesh.Indices.IsEmpty())
	{
		FAcRuntimeStaticMeshSection& Whole = Mesh.Sections.AddDefaulted_GetRef();
		Whole.FirstIndex = 0;
		Whole.IndexCount = static_cast<uint32>(Mesh.Indices.Num());
	}
	return Mesh;
}

bool AcWornGarments::MergeRegionMaps(TConstArrayView<AcItemReplacement::FRegionMap> Maps, AcItemReplacement::FRegionMap& Out)
{
	using FRegionMap = AcItemReplacement::FRegionMap;
	Out = FRegionMap();
	bool bAny = false;
	for (const FRegionMap& Map : Maps)
	{
		const bool bIndexes = Algo::AnyOf(Map.Indices, [](uint16 Index) { return Index != FRegionMap::NoIndex; });
		if (!bIndexes || Map.Size <= 0 || Map.Indices.Num() != Map.Size * Map.Size)
		{
			continue;
		}
		if (!bAny)
		{
			Out.Size = Map.Size;
			Out.BasePaletteId = Map.BasePaletteId;
			Out.Indices.Init(FRegionMap::NoIndex, Map.Size * Map.Size);
			bAny = true;
		}
		if (Map.Size != Out.Size || Map.BasePaletteId != Out.BasePaletteId)
		{
			continue;
		}
		for (int32 Texel = 0; Texel < Out.Indices.Num(); ++Texel)
		{
			if (Out.Indices[Texel] == FRegionMap::NoIndex)
			{
				Out.Indices[Texel] = Map.Indices[Texel];
			}
		}
	}
	return bAny;
}

static bool AcWornVertexIsWorn(const FAcRuntimeSkinnedVertex& Vertex, TConstArrayView<int32> BoneParts, uint64 WornParts)
{
	int32 Heaviest = 0;
	for (int32 Influence = 1; Influence < 4; ++Influence)
	{
		if (Vertex.BoneWeights[Influence] > Vertex.BoneWeights[Heaviest])
		{
			Heaviest = Influence;
		}
	}
	const int32 Bone = Vertex.InfluenceBone(Heaviest);
	const int32 Part = BoneParts.IsValidIndex(Bone) ? BoneParts[Bone] : INDEX_NONE;
	return Part >= 0 && Part < 64 && (WornParts & (uint64(1) << Part)) != 0;
}

FAcRuntimeSkeletalMeshData AcWornGarments::CoverBody(const FAcRuntimeSkeletalMeshData& Body, TConstArrayView<int32> BoneParts,
	uint64 WornParts)
{
	FAcRuntimeSkeletalMeshData Out;
	Out.Bones = Body.Bones;
	Out.Vertices = Body.Vertices;
	Out.NumTexCoords = Body.NumTexCoords;
	Out.bVertexColors = Body.bVertexColors;
	TBitArray<> Worn(false, Body.Vertices.Num());
	for (int32 Index = 0; Index < Body.Vertices.Num(); ++Index)
	{
		Worn[Index] = AcWornVertexIsWorn(Body.Vertices[Index], BoneParts, WornParts);
	}
	auto KeepRange = [&Body, &Out, &Worn](uint32 First, uint32 Count)
	{
		const uint32 End = FMath::Min<uint32>(First + Count, static_cast<uint32>(Body.Indices.Num()));
		for (uint32 Corner = First; Corner + 2 < End; Corner += 3)
		{
			const uint32 A = Body.Indices[Corner], B = Body.Indices[Corner + 1], C = Body.Indices[Corner + 2];
			const bool bHidden = Worn.IsValidIndex(A) && Worn.IsValidIndex(B) && Worn.IsValidIndex(C) &&
				Worn[A] && Worn[B] && Worn[C];
			if (!bHidden)
			{
				Out.Indices.Append({A, B, C});
			}
		}
	};
	if (Body.Sections.IsEmpty())
	{
		KeepRange(0, static_cast<uint32>(Body.Indices.Num()));
		return Out;
	}
	for (const FAcRuntimeSkeletalMeshSection& Section : Body.Sections)
	{
		const uint32 First = static_cast<uint32>(Out.Indices.Num());
		KeepRange(Section.FirstIndex, Section.IndexCount);
		if (static_cast<uint32>(Out.Indices.Num()) > First)
		{
			FAcRuntimeSkeletalMeshSection& Kept = Out.Sections.Add_GetRef(Section);
			Kept.FirstIndex = First;
			Kept.IndexCount = static_cast<uint32>(Out.Indices.Num()) - First;
		}
	}
	return Out;
}

static int32 AcWornNearestCluster(const FVector3f& Color, TConstArrayView<FVector3f> Centroids)
{
	int32 Best = 0;
	float BestDistance = TNumericLimits<float>::Max();
	for (int32 Cluster = 0; Cluster < Centroids.Num(); ++Cluster)
	{
		const float Distance = FVector3f::DistSquared(Color, Centroids[Cluster]);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = Cluster;
		}
	}
	return Best;
}

void AcWornGarments::MeasureTints(const FAcCreaturePilotPalette& Palette, TConstArrayView<FAcWornTintSurface> Surfaces,
	TFunctionRef<TConstArrayView<uint32>(const FAcWornTintSurface&)> ColorsFor,
	FLinearColor (&OutTints)[FAcCreaturePilotPalette::RegionCount], FAcPaletteTexels* OutTexels)
{
	FAcPaletteTexels Texels;
	for (const FAcWornTintSurface& Surface : Surfaces)
	{
		AcAccumulatePaletteCounts(Surface.Counts, ColorsFor(Surface), Texels);
	}
	for (int32 Region = 0; Region < FAcCreaturePilotPalette::RegionCount; ++Region)
	{
		const FAcCreaturePilotTintRegion& TintRegion = Palette.Regions[Region];
		const TOptional<FLinearColor> Live = TintRegion.Reach > 0 && !TintRegion.Ranges.IsEmpty()
			? AcPaletteTexelsMean(Texels, TintRegion.Ranges) : TOptional<FLinearColor>();
		OutTints[Region] = Live.IsSet()
			? AcCreatureRegionTint(Live.GetValue(), TintRegion.Reference, TintRegion.Authored) : FLinearColor::White;
	}
	if (OutTexels)
	{
		*OutTexels = MoveTemp(Texels);
	}
}

AcItemReplacement::FRegionMap AcWornGarments::UnifyRegionsByColor(TConstArrayView<FColor> Pixels, int32 Width,
	int32 Height, const AcItemReplacement::FRegionMap& Map, int32 Count)
{
	using FRegionMap = AcItemReplacement::FRegionMap;
	FRegionMap Out = Map;
	if (Width <= 0 || Height <= 0 || Pixels.Num() != Width * Height || Map.Size <= 0 ||
		Map.Indices.Num() != Map.Size * Map.Size || Count <= 0)
	{
		return Out;
	}
	// The authored colour at each indexed map texel (AcItemRecolor::BuildRegions' texel convention: map texel = pixel * Size / extent).
	TArray<FVector3f> Colors;
	TArray<int32> Texels;
	for (int32 Y = 0; Y < Map.Size; ++Y)
	{
		for (int32 X = 0; X < Map.Size; ++X)
		{
			if (Map.Indices[Y * Map.Size + X] == FRegionMap::NoIndex)
			{
				continue;
			}
			const FColor& Pixel = Pixels[((Y * Height) / Map.Size) * Width + (X * Width) / Map.Size];
			Colors.Add(FVector3f(Pixel.R, Pixel.G, Pixel.B));
			Texels.Add(Y * Map.Size + X);
		}
	}
	if (Colors.IsEmpty())
	{
		return Out;
	}
	// Deterministic seeds spread over the brightness order, then k-means.
	TArray<int32> Order;
	Order.SetNum(Colors.Num());
	for (int32 Index = 0; Index < Order.Num(); ++Index)
	{
		Order[Index] = Index;
	}
	Order.StableSort([&Colors](int32 Left, int32 Right)
	{
		return Colors[Left].X + Colors[Left].Y + Colors[Left].Z < Colors[Right].X + Colors[Right].Y + Colors[Right].Z;
	});
	const int32 Clusters = FMath::Min(Count, Colors.Num());
	TArray<FVector3f> Centroids;
	for (int32 Cluster = 0; Cluster < Clusters; ++Cluster)
	{
		Centroids.Add(Colors[Order[((2 * Cluster + 1) * Order.Num()) / (2 * Clusters)]]);
	}
	TArray<int32> Assignment;
	Assignment.Init(0, Colors.Num());
	for (int32 Pass = 0; Pass < 12; ++Pass)
	{
		TArray<FVector3f> Sums;
		TArray<int32> Counts;
		Sums.Init(FVector3f::ZeroVector, Clusters);
		Counts.Init(0, Clusters);
		for (int32 Texel = 0; Texel < Colors.Num(); ++Texel)
		{
			Assignment[Texel] = AcWornNearestCluster(Colors[Texel], Centroids);
			Sums[Assignment[Texel]] += Colors[Texel];
			++Counts[Assignment[Texel]];
		}
		for (int32 Cluster = 0; Cluster < Clusters; ++Cluster)
		{
			if (Counts[Cluster] > 0)
			{
				Centroids[Cluster] = Sums[Cluster] / static_cast<float>(Counts[Cluster]);
			}
		}
	}
	// Each cluster's dominant index (the lowest index on a tie, so the result does not depend on map order).
	TArray<TMap<uint16, int32>> Votes;
	Votes.SetNum(Clusters);
	for (int32 Texel = 0; Texel < Colors.Num(); ++Texel)
	{
		++Votes[Assignment[Texel]].FindOrAdd(Map.Indices[Texels[Texel]]);
	}
	TArray<uint16> Dominant;
	Dominant.Init(FRegionMap::NoIndex, Clusters);
	for (int32 Cluster = 0; Cluster < Clusters; ++Cluster)
	{
		int32 Best = 0;
		for (const TPair<uint16, int32>& Vote : Votes[Cluster])
		{
			if (Vote.Value > Best || (Vote.Value == Best && Vote.Key < Dominant[Cluster]))
			{
				Best = Vote.Value;
				Dominant[Cluster] = Vote.Key;
			}
		}
	}
	for (int32 Texel = 0; Texel < Colors.Num(); ++Texel)
	{
		Out.Indices[Texels[Texel]] = Dominant[Assignment[Texel]];
	}
	return Out;
}

void UAcWornGarments::EnsureCatalog()
{
	if (bCatalogRead)
	{
		return;
	}
	bCatalogRead = true;
	auto Read = [this](const FString& Path, const FString& Root, bool bLocal)
	{
		FString Json, Error;
		FAcWornCatalog Parsed;
		if (!FPaths::FileExists(Path))
		{
			return;
		}
		if (!FFileHelper::LoadFileToString(Json, *Path) || !AcWornGarments::ReadRegistrations(Json, Root, bLocal, Parsed, Error))
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN registrations %s rejected: %s"), *Path, *Error);
			return;
		}
		// The local override is checked against the promoted catalog too: a tie across the two is refused, and a
		// local piece for a GfxObj and texture set the promoted catalog already covers replaces it.
		TArray<FAcWornGarmentRegistration> Combined = Garments;
		Combined.Append(Parsed.Garments);
		if (AcWornGarments::FindTie(Combined, Error))
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN registrations %s rejected: %s"), *Path, *Error);
			return;
		}
		for (const FAcWornPieceRegistration& Piece : Parsed.Pieces)
		{
			Pieces.RemoveAll([&Piece](const FAcWornPieceRegistration& Other)
			{
				return Other.GfxObj == Piece.GfxObj && Other.Textures.OrderIndependentCompareEqual(Piece.Textures);
			});
		}
		UE_LOG(LogAcCharacter, Display, TEXT("AC_WORN %d garments, %d pieces from %s"), Parsed.Garments.Num(),
			Parsed.Pieces.Num(), *Path);
		Garments = MoveTemp(Combined);
		Pieces.Append(MoveTemp(Parsed.Pieces));
	};
	const FString Promoted = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Mattekar/WornPayloads"));
	Read(FPaths::Combine(Promoted, TEXT("registrations.json")), Promoted, false);
#if !UE_BUILD_SHIPPING
	// A local override adds garments for audition; it never ships.
	Read(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("WornPilot/registrations.json")), FPaths::ProjectDir(), true);
#endif
}

const UAcWornGarments::FPayload* UAcWornGarments::FindPayload(const FString& Directory)
{
	if (const TUniquePtr<FPayload>* Found = Payloads.Find(Directory))
	{
		return Found->Get();
	}
	if (FailedPayloads.Contains(Directory))
	{
		return nullptr;
	}
	TUniquePtr<FPayload> Payload = MakeUnique<FPayload>();
	FString Json, Error;
	UMaterialInstanceDynamic* Material = nullptr;
	if (!FFileHelper::LoadFileToString(Json, *FPaths::Combine(Directory, TEXT("mesh.json"))))
	{
		Error = TEXT("cannot read mesh.json");
	}
	else if (AcReadCreaturePilotPayload(Json, Payload->Mesh, Error))
	{
		Material = AcLoadCreaturePilotMaterial(Directory, Error);
	}
	if (!Material)
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN garment %s unavailable: %s"), *Directory, *Error);
		FailedPayloads.Add(Directory);
		return nullptr;
	}
	for (const FAcRuntimeSkeletalBone& Bone : Payload->Mesh.Bones)
	{
		Payload->Rest.Add(Bone.ParentIndex >= 0 ? Bone.Pose * Payload->Rest[Bone.ParentIndex] : Bone.Pose);
	}
	// An optional coarser level, drawn far away: the same bones, unwrap and maps with fewer triangles.
	const FString CoarsePath = FPaths::Combine(Directory, TEXT("lod1"), TEXT("mesh.json"));
	FAcRuntimeSkeletalMeshData Coarse;
	if (FPaths::FileExists(CoarsePath))
	{
		const bool bRead = FFileHelper::LoadFileToString(Json, *CoarsePath) && AcReadCreaturePilotPayload(Json, Coarse, Error);
		const bool bSameBones = bRead && Coarse.Bones.Num() == Payload->Mesh.Bones.Num() &&
			Algo::Compare(Coarse.Bones, Payload->Mesh.Bones, [](const FAcRuntimeSkeletalBone& Left, const FAcRuntimeSkeletalBone& Right)
			{
				return Left.Name == Right.Name && Left.ParentIndex == Right.ParentIndex;
			});
		if (bSameBones)
		{
			Payload->Coarse = MoveTemp(Coarse);
		}
		else
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN garment %s draws its detail level everywhere: lod1 %s"),
				*Directory, bRead ? TEXT("has other bones") : *Error);
		}
	}
	// Optional: the retail part widths of the body it was made on, which widening on other bodies compares to (#4892).
	const FString WidthsPath = FPaths::Combine(Directory, TEXT("widths.json"));
	Error = TEXT("cannot be read");
	if (FPaths::FileExists(WidthsPath) &&
		!(FFileHelper::LoadFileToString(Json, *WidthsPath) && AcWornGarments::ReadWidths(Json, Payload->ReferenceWidths, Error)))
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN garment %s does not widen to other bodies: widths.json %s"), *Directory,
			*Error);
		Payload->ReferenceWidths.Reset();
	}
	Payload->Material = Material;
	Materials.Add(Material);
	return Payloads.Add(Directory, MoveTemp(Payload)).Get();
}

const UAcWornGarments::FFit* UAcWornGarments::FindFit(const FString& Directory, const FPayload& Payload,
	const USkeletalMesh& RigidMesh)
{
	const TPair<FString, FObjectKey> Key(Directory, FObjectKey(&RigidMesh));
	if (const TUniquePtr<FFit>* Found = Fits.Find(Key))
	{
		return Found->Get();
	}
	if (FailedFits.Contains(Key))
	{
		return nullptr;
	}
	auto Fail = [this, &Key, &Directory](const FString& Error)
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN garment %s does not fit this body: %s"), *Directory, *Error);
		FailedFits.Add(Key);
		return nullptr;
	};
	// The fit works in the rig's own unscaled space from the part bones' reference poses, as the pilot's does.
	const FReferenceSkeleton& Reference = RigidMesh.GetRefSkeleton();
	TArray<FTransform> Bind;
	for (int32 Part = 0; Part < AcWornFitParts; ++Part)
	{
		const int32 Bone = Reference.FindBoneIndex(FName(*FString::Printf(TEXT("Part%02d"), Part)));
		if (Bone != Part + 1 || Reference.GetParentIndex(Bone) != 0)
		{
			return Fail(TEXT("the body has no human-order part skeleton"));
		}
		Bind.Add(Reference.GetRefBonePose()[Bone]);
	}
	const FAcCreaturePilotLayout* Layout = FAcCreaturePilotLayout::Detect(Bind);
	if (Layout != &FAcCreaturePilotLayout::Human())
	{
		return Fail(TEXT("the body's first 17 parts are not the human order"));
	}
	FAcCreaturePilotFit Fit;
	FString Error;
	TUniquePtr<FFit> Result = MakeUnique<FFit>();
	// A garment is only bind-fitted: it never plants feet, so its hem need not ride them.
	if (!Fit.Initialize(Payload.Mesh, Bind, Error, *Layout, false) ||
		!Fit.SolveBind(Result->Fitted, Error, FAcCreaturePilotFitSettings()))
	{
		return Fail(Error);
	}
	Result->BoneParts = TArray<int32>(Fit.GetBoneParts());
	return Fits.Add(Key, MoveTemp(Result)).Get();
}

void UAcWornGarments::Resolve(const USkeletalMesh& RigidMesh, TConstArrayView<uint32> PartGfx, TArray<FAcWornGarmentDraw>& Out)
{
	Out.Reset();
	EnsureCatalog();
	for (const int32 Index : AcWornGarments::Match(Garments, PartGfx))
	{
		const FAcWornGarmentRegistration& Garment = Garments[Index];
		const FPayload* Payload = FindPayload(Garment.Directory);
		const FFit* Fit = Payload ? FindFit(Garment.Directory, *Payload, RigidMesh) : nullptr;
		if (!Fit)
		{
			continue;
		}
		FAcWornGarmentDraw& Draw = Out.AddDefaulted_GetRef();
		Draw.Directory = Garment.Directory;
		Draw.Authored = &Payload->Mesh;
		Draw.AuthoredRest = &Payload->Rest;
		Draw.Fitted = &Fit->Fitted;
		Draw.BoneParts = &Fit->BoneParts;
		Draw.ReferenceWidths = &Payload->ReferenceWidths;
		Draw.Material = Payload->Material;
		Draw.Coarse = Payload->Coarse.GetPtrOrNull();
		Draw.Covered.Init(false, PartGfx.Num());
		for (const TPair<int32, uint32>& Entry : Garment.Entries)
		{
			Draw.Covered[Entry.Key] = true;
		}
	}
}

bool UAcWornGarments::HasPieces(uint32 GfxObj)
{
	EnsureCatalog();
	return Pieces.ContainsByPredicate([GfxObj](const FAcWornPieceRegistration& Piece) { return Piece.GfxObj == GfxObj; });
}

bool UAcWornGarments::ResolvePiece(uint32 GfxObj, TConstArrayView<uint32> PartTextures,
	const TMap<uint32, uint32>& Retarget, FAcWornPieceDraw& Out, bool& bOutPending)
{
	bOutPending = false;
	EnsureCatalog();
	const int32 Index = AcWornGarments::SelectPiece(Pieces, GfxObj, PartTextures, Retarget);
	if (Index == INDEX_NONE || FailedPieces.Contains(Pieces[Index].Directory))
	{
		return false;
	}
	const FString& Directory = Pieces[Index].Directory;
	UStaticMesh* Built = AcItemReplacement::RequestMesh(*this, Directory, bOutPending);
	if (bOutPending)
	{
		return false;
	}
	const FAcRuntimeStaticMeshData* Mesh = Built ? AcItemReplacement::FindPayloadMesh(Directory, 0) : nullptr;
	int32 FirstSlot = 0, SlotCount = 0;
	if (!Built || !Mesh || !AcItemReplacement::FindLodSlots(Directory, 0, FirstSlot, SlotCount) ||
		SlotCount != Mesh->Sections.Num())
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN piece %s for 0x%08X unavailable"), *Directory, GfxObj);
		FailedPieces.Add(Directory);
		return false;
	}
	PieceMeshes.AddUnique(Built);
	Out.Directory = Directory;
	Out.Mesh = Mesh;
	Out.Materials.Reset();
	const TArray<FStaticMaterial>& Static = Built->GetStaticMaterials();
	for (int32 Slot = FirstSlot; Slot < FirstSlot + SlotCount; ++Slot)
	{
		Out.Materials.Add(Static.IsValidIndex(Slot) ? Static[Slot].MaterialInterface.Get() : nullptr);
	}
	return true;
}

TArray<FString> UAcWornGarments::GetDirectories() const
{
	TArray<FString> Directories;
	for (const FAcWornGarmentRegistration& Garment : Garments)
	{
		Directories.AddUnique(Garment.Directory);
	}
	for (const FAcWornPieceRegistration& Piece : Pieces)
	{
		Directories.AddUnique(Piece.Directory);
	}
	return Directories;
}

void UAcWornGarments::Reset()
{
	bCatalogRead = false;
	Garments.Reset();
	Pieces.Reset();
	FailedPieces.Reset();
	PieceMeshes.Reset();
	Payloads.Reset();
	FailedPayloads.Reset();
	Fits.Reset();
	FailedFits.Reset();
	Materials.Reset();
}
