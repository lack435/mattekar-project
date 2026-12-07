#include "AcDrudgePassageFit.h"

#include "AcDrudgeHall.h"
#include "AcWorldStreamerTypes.h"

static constexpr uint32 PassageBendFirstShape = 0x00FF0000;
static constexpr uint32 PassageBendMiddleShape = 0x00FF0002;
static constexpr uint32 PassageBendLastShape = 0x00FF0001;
static constexpr uint32 Diagonal = 0x00EE0000;
static constexpr uint32 ParallelDiagonal = 0x01710000;
static constexpr uint32 OppositeDiagonal = 0x01710001;

static bool IsBend(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x0800016C, 0x08000167, 0x08000168, 0x0800016B, 0x08000034};
	return (Cell.ShapeKey == PassageBendFirstShape || Cell.ShapeKey == PassageBendMiddleShape || Cell.ShapeKey == PassageBendLastShape) && Cell.Surfaces == Finishes;
}

static bool IsDiagonal(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x0800016B, 0x08000168, 0x08000167, 0x0800016C, 0x08000034};
	return (Cell.ShapeKey == Diagonal || Cell.ShapeKey == ParallelDiagonal || Cell.ShapeKey == OppositeDiagonal)
		&& Cell.Surfaces == Finishes;
}

bool AcDrudgePassageFit::NeedsHalfTurn(const FAcEnvCell& Cell)
{
	// The opposite diagonal and the east chamber entrance turn their shared donor through 180 degrees.
	return Cell.ShapeKey == OppositeDiagonal || Cell.ShapeKey == 0x01DF0002 || Cell.ShapeKey == 0x01E30001;
}

/** A cell of a passage fork: the five-cell fork (environment 0x0100), the single bend and its mirror meeting at
 *  the stem, or the three-cell one (0x011A), whose arms turn on a chamfer round a flat nose. A fork's cells share
 *  one frame, so each one's lining stands alone, as a straight passage's does. */
static bool IsFork(const FAcEnvCell& Cell)
{
	static const TArray<uint32> FiveCell{0x0800016B, 0x08000168, 0x08000167, 0x0800016C, 0x08000034};
	static const TArray<uint32> ThreeCell{0x0800016C, 0x08000167, 0x0800016B, 0x08000168, 0x08000034};
	const uint32 Environment = Cell.ShapeKey >> 16;
	const uint32 Structure = Cell.ShapeKey & 0xFFFF;
	return (Environment == 0x0100 && Structure <= 4 && Cell.Surfaces == FiveCell) ||
		(Environment == 0x011A && Structure <= 2 && Cell.Surfaces == ThreeCell);
}

static bool IsAngledTee(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x08000168, 0x0800016B, 0x08000167, 0x0800016C, 0x08000034};
	return (Cell.ShapeKey == 0x010C0000 || Cell.ShapeKey == 0x010C0001) && Cell.Surfaces == Finishes;
}

static bool IsWindowPassage(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x08000167, 0x0800016C, 0x08000168, 0x0800016B, 0x08000139, 0x080000DD, 0x0800018E};
	return Cell.ShapeKey >= 0x029F0000 && Cell.ShapeKey <= 0x029F000B && Cell.Surfaces == Finishes;
}

static bool IsWindowGallery(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x08000168, 0x0800016B, 0x080000DD, 0x0800016C, 0x08000167};
	return Cell.ShapeKey >= 0x02A70000 && Cell.ShapeKey <= 0x02A70008 && Cell.Surfaces == Finishes;
}

static bool IsHalfPassage(const FAcEnvCell& Cell)
{
	// Only the floor, ceiling and two wall slots are drawn by this connector.
	return Cell.ShapeKey == 0x05980004 && Cell.Surfaces.IsValidIndex(9) &&
		Cell.Surfaces[2] == 0x08000167 && Cell.Surfaces[6] == 0x0800016C &&
		Cell.Surfaces[8] == 0x0800016B && Cell.Surfaces[9] == 0x08000168;
}

static bool IsChamberEntrance(const FAcEnvCell& Cell)
{
	// The single side entrances have the same sloped cut, but share their floor slot with the chamber.
	const bool bSingleEntrance = Cell.ShapeKey == 0x01E30001 || Cell.ShapeKey == 0x01E50001;
	const bool bThreeEntrances = Cell.ShapeKey >= 0x01DF0001 && Cell.ShapeKey <= 0x01DF0003;
	const int32 FloorSlot = bSingleEntrance ? 0 : 7;
	return (bSingleEntrance || bThreeEntrances) && Cell.Surfaces.IsValidIndex(FMath::Max(6, FloorSlot)) &&
		Cell.Surfaces[4] == 0x08000168 && Cell.Surfaces[5] == 0x0800016B &&
		Cell.Surfaces[6] == 0x0800016C && Cell.Surfaces[FloorSlot] == 0x08000167;
}

bool AcDrudgePassageFit::IsCandidate(const FAcEnvCell& Cell)
{
	return IsBend(Cell) || IsDiagonal(Cell) || IsFork(Cell) || IsAngledTee(Cell) || IsWindowPassage(Cell) ||
		IsWindowGallery(Cell) || IsHalfPassage(Cell) || IsChamberEntrance(Cell);
}

static const FAcEnvCell* ForkArmNeighbour(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if ((Cell.ShapeKey != 0x011A0000 && Cell.ShapeKey != 0x011A0001 && Cell.ShapeKey != 0x01000001)
		|| !IsFork(Cell)) { return nullptr; }
	const bool bEast = Cell.ShapeKey == 0x011A0000;
	const double MouthX = bEast ? 5. : -5.;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds || !FMath::IsNearlyEqual(Portal.Min.X, MouthX, .01)
			|| !FMath::IsNearlyEqual(Portal.Max.X, MouthX, .01)) { continue; }
		return FindCell(Portal.OtherCell);
	}
	return nullptr;
}

int32 AcDrudgePassageFit::ForkPostQuarter(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.ShapeKey >> 16 != 0x011A) { return INDEX_NONE; }
	const FAcEnvCell* Other = ForkArmNeighbour(Cell, FindCell);
	if (!Other || !IsDiagonal(*Other)) { return INDEX_NONE; }
	return Cell.ShapeKey == 0x011A0000 ? 1 : 3;
}

using FFindPassageCell = TFunctionRef<const FAcEnvCell*(uint16)>;

namespace
{
	struct FBend
	{
		const FAcEnvCell* Ends[2]{};
		const FAcEnvCell* Outside[2]{};
		uint16 FirstIndex = 0;
	};
}

static bool SameBend(const FAcEnvCell& A, const FAcEnvCell& B)
{
	return A.AcPos.Equals(B.AcPos, .01) && A.AcRot.Equals(B.AcRot, .001);
}

/** The three parts of one bend share a frame. Read both ends through the middle,
 * including the two cells beyond them, before choosing a continuous field. */
static bool ReadBend(const FAcEnvCell& Cell, FFindPassageCell Find, FBend& OutBend)
{
	if (!IsBend(Cell) || Cell.Portals.Num() != 2) { return false; }
	const FAcEnvCell* Middle = &Cell;
	if (Cell.ShapeKey != PassageBendMiddleShape)
	{
		Middle = nullptr;
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const FAcEnvCell* Next = Find(Portal.OtherCell);
			if (Next && Next->ShapeKey == PassageBendMiddleShape && IsBend(*Next) && SameBend(Cell, *Next)) { Middle = Next; }
		}
	}
	if (!Middle || Middle->Portals.Num() != 2) { return false; }
	for (const FAcEnvCellPortal& Portal : Middle->Portals)
	{
		const FAcEnvCell* End = Find(Portal.OtherCell);
		if (!End || End->ShapeKey == PassageBendMiddleShape || !IsBend(*End) || !SameBend(*Middle, *End) || End->Portals.Num() != 2) { return false; }
		const int32 Side = End->ShapeKey == PassageBendFirstShape ? 0 : 1;
		OutBend.Ends[Side] = End;
		if (Side == 0) { OutBend.FirstIndex = Portal.OtherCell; }
		bool bReturns = false;
		for (const FAcEnvCellPortal& Opening : End->Portals)
		{
			const FAcEnvCell* Next = Find(Opening.OtherCell);
			if (Next == Middle) { bReturns = true; }
			else { OutBend.Outside[Side] = Next; }
		}
		if (!bReturns || !OutBend.Outside[Side]) { return false; }
	}
	return OutBend.Ends[0] && OutBend.Ends[1] && (&Cell == Middle || &Cell == OutBend.Ends[0] || &Cell == OutBend.Ends[1]);
}

static FString BendMesh(const FAcEnvCell& Cell, FFindPassageCell Find)
{
	FBend Current{};
	if (!ReadBend(Cell, Find, Current)) { return {}; }
	const int32 Part = Cell.ShapeKey == PassageBendFirstShape ? 0 : Cell.ShapeKey == PassageBendMiddleShape ? 1 : 2;
	const auto StandaloneLining = [&Current, Part, Find]()
	{
		const FAcEnvCell& Beyond = *Current.Outside[0];
		const bool bHall = AcDrudgeHall::FloorSlots(Beyond) && AcDrudgeHall::MatchesSurroundings(Beyond, Find);
		return FString::Printf(TEXT("bend_%s_%d"), bHall ? TEXT("hall") : TEXT("single0"), Part);
	};
	// Only pairs and triples have special shared carvings. Once the run is longer,
	// dress this complete bend in its own frame without walking the rest of the dungeon.
	FBend Start = Current;
	int32 Entry = 0;
	for (int32 Steps = 0; IsBend(*Start.Outside[Entry]); ++Steps)
	{
		FBend Next{};
		const FAcEnvCell* Mouth = Start.Outside[Entry];
		if (!ReadBend(*Mouth, Find, Next)) { return {}; }
		const int32 Near = Mouth == Next.Ends[0] ? 0 : 1;
		if (Next.Outside[Near] != Start.Ends[Entry]) { return {}; }
		if (Steps >= 2) { return StandaloneLining(); }
		Start = Next;
		Entry = 1 - Near;
	}
	int32 Ordinal = INDEX_NONE;
	int32 Count = 0;
	int32 Entries[3]{};
	FBend End = Start;
	for (;;)
	{
		if (Count == 3) { return StandaloneLining(); }
		if (End.FirstIndex == Current.FirstIndex) { Ordinal = Count; }
		Entries[Count++] = Entry;
		const FAcEnvCell* Mouth = End.Outside[1 - Entry];
		if (!IsBend(*Mouth)) { break; }
		FBend Next{};
		if (!ReadBend(*Mouth, Find, Next)) { return {}; }
		const int32 NextEntry = Mouth == Next.Ends[0] ? 0 : 1;
		if (Next.Outside[NextEntry] != End.Ends[1 - Entry]) { return {}; }
		End = Next;
		Entry = NextEntry;
	}
	if (Ordinal == INDEX_NONE) { return {}; }
	if (Count == 2 && Entries[0] == 1 && Entries[1] == 0)
	{
		if (Start.FirstIndex > End.FirstIndex) { Ordinal = 1 - Ordinal; }
		return FString::Printf(TEXT("bend_pair%d_%d"), Ordinal, Part);
	}
	if (Count == 3 && Entries[0] != Entries[1] && Entries[0] == Entries[2])
	{
		if (Entries[0] == 1) { Ordinal = 2 - Ordinal; }
		return FString::Printf(TEXT("bend_triple%d_%d"), Ordinal, Part);
	}
	return StandaloneLining();
}

static bool HasSavedJoin(const FString& Name, bool bHigh)
{
	return Name == TEXT("bend_single0_0") || Name == TEXT("bend_single0_2")
		|| Name == (bHigh ? TEXT("bend_triple0_0") : TEXT("bend_hall_2"));
}

AcDrudgePassageFit::ERampJoin AcDrudgePassageFit::RampJoin(const FAcEnvCell& Bend, const FAcEnvCell& Ramp,
	bool bHigh, FFindPassageCell Find)
{
	const bool bFirst = Bend.ShapeKey == PassageBendFirstShape;
	FBend Parts{};
	if ((!bFirst && Bend.ShapeKey != PassageBendLastShape) || !ReadBend(Bend, Find, Parts) || Parts.Outside[bFirst ? 0 : 1] != &Ramp
		|| !Ramp.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal) { return Find(Portal.OtherCell) == &Bend; }))
	{
		return ERampJoin::None;
	}
	// Both half-openings are five metres from their cell origins. Height and facing
	// distinguish the crest and foot even on flights with a bend at each end.
	const FVector BendAxis = Bend.AcRot.RotateVector(bFirst ? -FVector::XAxisVector : -FVector::YAxisVector);
	const FVector RampAxis = Ramp.AcRot.GetAxisY() * (bHigh ? 1.0 : -1.0);
	const FVector BendMouthPoint = Bend.AcPos + 5.0 * BendAxis;
	const FVector RampMouth = Ramp.AcPos + 5.0 * RampAxis + FVector(0, 0, bHigh ? 0 : -6);
	if (!BendMouthPoint.Equals(RampMouth, .02) || FVector::DotProduct(BendAxis, RampAxis) > -.9999)
	{
		return ERampJoin::None;
	}
	const FString Name = BendMesh(Bend, Find);
	if (Name.IsEmpty()) { return ERampJoin::Frame; }
	if (!HasSavedJoin(Name, bHigh)) { return ERampJoin::None; }
	return bFirst ? ERampJoin::First : ERampJoin::Last;
}

void AcDrudgePassageFit::AppendRampJoinMeshes(TArray<FString>& OutNames)
{
	for (const TCHAR* Surface : {TEXT("floor"), TEXT("west"), TEXT("east"), TEXT("trim")})
	{
		OutNames.Add(FString(TEXT("joint_ramp_body_")) + Surface);
	}
	OutNames.Add(TEXT("joint_bend_0_stones"));
	OutNames.Add(TEXT("joint_bend_2_stones"));
	for (const TCHAR* Name : {TEXT("bend_single0_0"), TEXT("bend_single0_2"), TEXT("bend_triple0_0"), TEXT("bend_hall_2")})
	{
		const FString Prefix = FString(TEXT("joint_")) + Name;
		OutNames.Add(Prefix + TEXT("_body"));
		if (HasSavedJoin(Name, false)) { OutNames.Add(Prefix + TEXT("_low")); }
		if (HasSavedJoin(Name, true)) { OutNames.Add(Prefix + TEXT("_high")); }
	}
	for (const TCHAR* Height : {TEXT("low"), TEXT("high")})
	{
		for (const TCHAR* Kind : {TEXT("plain"), TEXT("sill"), TEXT("first"), TEXT("last"), TEXT("frame")})
		{
			const FString Name = FString::Printf(TEXT("joint_ramp_%s_%s"), Height, Kind);
			OutNames.Add(Name);
			OutNames.Add(Name + TEXT("_trim"));
		}
	}
}

/** Across the two environments, join an isolated pair. In a longer mixed run keep the
 * original pair's carved seam and use the standalone lining at its outer mouth. */
static bool SharesDiagonalField(const FAcEnvCell& Cell, const FAcEnvCell& Other, FFindPassageCell Find)
{
	if (!IsDiagonal(Other)) { return false; }
	if ((Cell.ShapeKey == Diagonal) == (Other.ShapeKey == Diagonal)) { return true; }
	const auto HasThird = [Find](const FAcEnvCell& End, const FAcEnvCell& Mate)
	{
		return End.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal)
		{
			const FAcEnvCell* Next = Find(Portal.OtherCell);
			return Next && Next != &Mate && IsDiagonal(*Next);
		});
	};
	return !HasThird(Cell, Other) && !HasThird(Other, Cell);
}

static FString DiagonalMesh(const FAcEnvCell& Cell, FFindPassageCell Find)
{
	if (Cell.Portals.Num() != 2) { return {}; }
	const TCHAR* Standalone = TEXT("diagonal_1_0_f");
	const FAcEnvCellPortal* Join = nullptr;
	const FAcEnvCell* Mate = nullptr;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = Find(Portal.OtherCell);
		if (!Other || !Portal.bHasBounds) { return {}; }
		if (SharesDiagonalField(Cell, *Other, Find))
		{
			// The middle of a longer run fits the same two mouths as a standalone diagonal.
			if (Join) { return Standalone; }
			Join = &Portal;
			Mate = Other;
		}
	}
	if (!Join) { return Standalone; }
	if (Mate->Portals.Num() != 2) { return {}; }
	const FAcEnvCellPortal* Return = nullptr;
	bool bContinues = false;
	for (const FAcEnvCellPortal& Portal : Mate->Portals)
	{
		const FAcEnvCell* Other = Find(Portal.OtherCell);
		if (!Other) { return {}; }
		if (Other == &Cell) { Return = &Portal; }
		else { bContinues = SharesDiagonalField(*Mate, *Other, Find); }
	}
	if (!Return) { return {}; }
	if (bContinues) { return Standalone; }
	const bool bFirst = Return->OtherCell < Join->OtherCell;
	const double WestInCell = AcDrudgePassageFit::NeedsHalfTurn(Cell) ? 5. : -5.;
	const bool bWestJoin = FMath::IsNearlyEqual(Join->Min.X, WestInCell, .01) && FMath::IsNearlyEqual(Join->Max.X, WestInCell, .01);
	return FString::Printf(TEXT("diagonal_2_%d_%s"), bFirst ? 0 : 1, bWestJoin != bFirst ? TEXT("f") : TEXT("r"));
}

FString AcDrudgePassageFit::Choose(const FAcEnvCell& Cell, FFindPassageCell Find)
{
	if (IsHalfPassage(Cell)) { return TEXT("half_passage_stone"); }
	if (IsChamberEntrance(Cell)) { return Cell.ShapeKey == 0x01DF0003 ? TEXT("chamber_link_north") : TEXT("chamber_link_side"); }
	if (IsWindowGallery(Cell))
	{
		static const TCHAR* const Pieces[]{
			TEXT("window_gallery_north"), TEXT("window_gallery_walkway"),
			TEXT("window_gallery_north_center"), TEXT("window_gallery_north_east"), TEXT("window_gallery_north_west"),
			TEXT("window_gallery_south"),
			TEXT("window_gallery_south_center"), TEXT("window_gallery_south_east"), TEXT("window_gallery_south_west")
		};
		return Pieces[Cell.ShapeKey - 0x02A70000];
	}
	if (IsWindowPassage(Cell))
	{
		// The bridge and gallery share sloping walls and window recesses, but
		// the bridge owns a raised deck and a triangular return on each flank.
		static const TCHAR* const Pieces[]{
			TEXT("window_passage_0"), TEXT("window_passage_1"), TEXT("window_passage_2"), TEXT("window_passage_soffit"),
			TEXT("window_gallery_south"), TEXT("window_gallery_north"),
			TEXT("window_gallery_north_center"), TEXT("window_gallery_north_east"), TEXT("window_gallery_north_west"),
			TEXT("window_gallery_south_center"), TEXT("window_gallery_south_east"), TEXT("window_gallery_south_west")
		};
		return Pieces[Cell.ShapeKey - 0x029F0000];
	}
	if (IsAngledTee(Cell))
	{
		if (Cell.ShapeKey == 0x010C0000) { return TEXT("angled_tee_stone"); }
		const FVector Mouth = Cell.AcPos - 5.0 * Cell.AcRot.GetAxisX();
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const FAcEnvCell* Other = Find(Portal.OtherCell);
			if (!Other || !IsDiagonal(*Other)) { continue; }
			// This cut continues the north mouth of the forward diagonal in its fitted frame.
			const FVector North = Other->AcRot.GetAxisY() * (NeedsHalfTurn(*Other) ? -1.0 : 1.0);
			if ((Other->AcPos + 5.0 * North).Equals(Mouth, .02) &&
				FVector::DotProduct(Cell.AcRot.GetAxisX(), North) > .9999 &&
				DiagonalMesh(*Other, Find) == TEXT("diagonal_2_1_f"))
			{
				return TEXT("angled_tee_branch_forward");
			}
		}
		return TEXT("angled_tee_branch");
	}
	if (IsBend(Cell)) { return BendMesh(Cell, Find); }
	if (IsFork(Cell))
	{
		FString Name = FString::Printf(TEXT("fork_%04x_%d"), Cell.ShapeKey >> 16, Cell.ShapeKey & 0xFFFF);
		const FAcEnvCell* Mate = ForkArmNeighbour(Cell, Find);
		// Matching mouths on the two fork shapes face one another across the same cut.
		const bool bEastArm = Cell.ShapeKey == 0x011A0000;
		const uint32 FacingShape = bEastArm ? 0x01000003 : Cell.ShapeKey == 0x01000001 ? 0x011A0001 : 0x01000001;
		const double MouthOffset = bEastArm ? 5. : -5.;
		if (Mate && Mate->ShapeKey == FacingShape && IsFork(*Mate)
			&& (Cell.AcPos + Cell.AcRot.GetAxisX() * MouthOffset).Equals(Mate->AcPos + Mate->AcRot.GetAxisX() * MouthOffset, .02)
			&& FVector::DotProduct(Cell.AcRot.GetAxisX(), Mate->AcRot.GetAxisX()) < -.9999)
		{
			return Name + (bEastArm ? TEXT("_fork_floor") : TEXT("_fork_wall"));
		}
		if (Cell.ShapeKey >> 16 == 0x011A && Mate && IsDiagonal(*Mate) && DiagonalMesh(*Mate, Find) == TEXT("diagonal_1_0_f"))
		{
			// The east fork arm continues the donor at its north cut; the west arm at its west cut.
			const int32 Axis = Cell.ShapeKey == 0x011A0000 ? 1 : 0;
			const double Edge = (Axis == 1 ? 5. : -5.) * (NeedsHalfTurn(*Mate) ? -1. : 1.);
			for (const FAcEnvCellPortal& Opening : Mate->Portals)
			{
				if (Find(Opening.OtherCell) == &Cell && Opening.bHasBounds &&
					FMath::IsNearlyEqual(Opening.Min[Axis], Edge, .01) && FMath::IsNearlyEqual(Opening.Max[Axis], Edge, .01))
				{
					Name += TEXT("_diagonal_floor");
					break;
				}
			}
		}
		return Name;
	}
	return IsDiagonal(Cell) ? DiagonalMesh(Cell, Find) : FString();
}

TArray<FString> AcDrudgePassageFit::LiningMeshes(const FAcEnvCell& Cell, FFindPassageCell Find)
{
	const FString Name = Choose(Cell, Find);
	if (Name.IsEmpty()) { return {}; }
	if (Cell.ShapeKey == 0x05980004)
	{
		return {Name, TEXT("half_passage_timber")};
	}
	if (Cell.ShapeKey == 0x02A70001)
	{
		return {Name, TEXT("window_gallery_soffit"), TEXT("window_passage_0_timber"), TEXT("window_passage_1_timber"), TEXT("window_passage_2_timber")};
	}
	if ((Cell.ShapeKey >= 0x029F0000 && Cell.ShapeKey <= 0x029F0002) || IsChamberEntrance(Cell))
	{
		return {Name, Name + TEXT("_timber")};
	}
	if (Cell.ShapeKey == 0x029F0004 || Cell.ShapeKey == 0x029F0005)
	{
		return {Name, Name + TEXT("_end")};
	}
	if (Cell.ShapeKey == 0x010C0000)
	{
		return {Name, TEXT("angled_tee_floor"), TEXT("passage_straight_timber")};
	}
	if (Cell.ShapeKey == 0x010C0001)
	{
		return {Name, TEXT("angled_tee_branch_timber")};
	}
	return {Name};
}
