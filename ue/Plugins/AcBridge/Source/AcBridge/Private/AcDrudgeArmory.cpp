#include "AcDrudgeArmory.h"

#include "AcWorldStreamerTypes.h"

namespace
{
struct FArmoryPart
{
	uint32 Shape;
	const TArray<uint32>& Surfaces;
	TArray<FString> Meshes;
};
}

namespace AcDrudgeArmory
{
static const TArray<uint32> Chamber{0x08000115, 0x0800016A, 0x08000167, 0x08000034, 0x0800011F};
static const TArray<uint32> Ramp{0x08000167, 0x0800016B, 0x08000168, 0x0800016C, 0x080000DF};
static const TArray<uint32> Passage{0x0800016B, 0x08000168, 0x08000167, 0x0800016C, 0x08000034};
static const TArray<uint32> Slab{0x080003E1};
static const TArray<FArmoryPart> Parts{
	{0x06260000, Chamber, {TEXT("armory_threshold"), TEXT("room_north_backing")}},
	{0x06260001, Chamber, {TEXT("armory_chamber_flags_a"), TEXT("armory_chamber_flags_b"), TEXT("armory_chamber_timber"), TEXT("armory_chamber_masonry")}},
	{0x01170000, Ramp, {TEXT("ramp_upper")}},
	{0x01170001, Ramp, {TEXT("armory_tee_west")}},
	{0x01170002, Ramp, {TEXT("ramp_lower")}},
	{0x01170003, Ramp, {TEXT("armory_tee_landing")}},
	{0x010E0000, Passage, {TEXT("armory_run_flags"), TEXT("armory_run_lining")}},
	{0x010E0001, Passage, {TEXT("armory_spur")}},
	{0x010A0000, Passage, {TEXT("armory_double_run_flags"), TEXT("armory_double_run_lining")}},
	{0x010A0001, Passage, {TEXT("armory_left_spur")}},
	{0x010A0002, Passage, {TEXT("armory_right_spur")}},
	{0x00CA0000, Slab, {TEXT("armory_slab_square")}},
	{0x016D0000, Slab, {TEXT("armory_slab_corner")}}
};

static const FArmoryPart* FindArmoryPart(const FAcEnvCell& Cell)
{
	return Parts.FindByPredicate([&Cell](const FArmoryPart& Part)
	{
		return Part.Shape == Cell.ShapeKey && Part.Surfaces == Cell.Surfaces;
	});
}

bool IsCandidate(const FAcEnvCell& Cell)
{
	return FindArmoryPart(Cell) != nullptr;
}

using FFindArmoryCell = TFunctionRef<const FAcEnvCell*(uint16)>;

static const FAcEnvCell* Neighbour(const FAcEnvCell& Cell, uint32 Shape, const TArray<uint32>& Surfaces, FFindArmoryCell Find)
{
	for (const FAcEnvCellPortal& Link : Cell.Portals)
	{
		if (const FAcEnvCell* Other = Find(Link.OtherCell))
		{
			if (Other->ShapeKey == Shape && Other->Surfaces == Surfaces)
			{
				return Other;
			}
		}
	}
	return nullptr;
}

TArray<FString> Meshes(const FAcEnvCell& Cell, FFindArmoryCell FindCell)
{
	const FArmoryPart* Part = FindArmoryPart(Cell);
	if (!Part) { return {}; }
	TArray<FString> Names = Part->Meshes;
	if (Cell.ShapeKey == 0x06260000 && (Neighbour(Cell, 0x01170002, Ramp, FindCell) || Neighbour(Cell, 0x01170001, Ramp, FindCell)))
	{
		Names[0] = TEXT("armory_ramp_threshold");
	}
	else if (Cell.ShapeKey == 0x01170002 && Neighbour(Cell, 0x06260000, Chamber, FindCell))
	{
		Names.Add(TEXT("ramp_lower_lintel"));
	}
	else if (Cell.Surfaces == Slab)
	{
		// Other buildings use these cap shapes too. Keep the finish over its two
		// corresponding hall bases. The native cap rotation supplies the course turn.
		static const TArray<uint32> SquareHall{0x08000114, 0x08000115, 0x08000034, 0x080000DD};
		static const TArray<uint32> CornerHall{0x08000114, 0x08000115, 0x080000DD};
		const bool bSquare = Cell.ShapeKey == 0x00CA0000;
		const FAcEnvCell* Base = Neighbour(Cell, bSquare ? 0x00700000 : 0x016E0000, bSquare ? SquareHall : CornerHall, FindCell);
		if (!Base) { return {}; }
		if (!bSquare)
		{
			if (const FAcEnvCell* Square = Neighbour(*Base, 0x00700000, SquareHall, FindCell))
			{
				const FVector Offset = Square->AcRot.UnrotateVector(Base->AcPos - Square->AcPos);
				Names[0] = FMath::Abs(Offset.X) > FMath::Abs(Offset.Y) ? TEXT("armory_slab_east") : TEXT("armory_slab_south");
			}
		}
	}
	return Names;
}

} // namespace AcDrudgeArmory
